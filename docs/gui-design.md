# MetOceanViewer v5 — Phase 4 design: the map shell

Status: **proposed, revision 2** (2026-12-15). Nothing here is built. Revision 1 was reviewed
by architecture-clarity-reviewer, uncle-bob-martin and bryce-lelbach; the owner answered its
questions as plan decisions 70–87. §13 maps each review finding to where it is resolved.

Inputs: `docs/rearchitecture-plan.md` (plan), `docs/providers-design.md` (PD),
`docs/station-catalog.md` (SC), `docs/harmonics-engine.md` (HE), `docs/cli.md`,
`docs/packaging.md`, and the skeleton in `src/ui/`.

**Evidence that is not in the repository.** The de-risking prototypes and the approved
whole-app mockup stay out of the repository (D79). The measurements this page relies on are
in §2.2, and the screens are described in §6.6. Every frame time in §2.2 was measured on
Mesa llvmpipe, a software renderer, in a 1600 × 1000 window. Those numbers rank designs and
show by what factor they differ. They say nothing about what a user with a GPU will see; the
real-hardware runs (GH1, GH2) measure that, and G16 records their numbers.

| Tag | Meaning | Defined in |
|---|---|---|
| `D#` | owner decision | plan §6 |
| `S#` | this page's own decision | §0.2 |
| `G#`, `GP`, `GC`, `GV`, `GH1`, `GH2`, `GM` | Phase 4 work package | §9 |
| `W-K`, `H9` | keychain and tides-provider work packages | PD §12 (W-K is scheduled in §9) |
| `F#` | review finding on revision 1 | §13 |
| `P14`, `B23` | PD's startup decision; the legacy update-dialog bug | PD §0, PD §11.1 |

---

## 0. Decisions

### 0.1 Owner decisions applied here

| D | In short | Where |
|---|---|---|
| 49, 80 | House design system: tokens, Inter, Material Symbols, controls on Qt Quick Templates (Basic is the fallback style), map controls at the window edge, system color scheme with Unknown as light, user override | §6 |
| 121 | A range may go past today when the CO-OPS parameter includes predictions | §4.7 |
| 104, 120, 163, 164 | The Data card at the left unfolds into the Data panel. The map's controls are a row under it, at the bottom left, that never moves | §5.6, §6.6 |
| 51, 71 | Pairing by spherical great-circle distance, default tolerance 100 m (pairing itself is Phase 6) | §5.3 |
| 55, 74 | Add data adds silently when nothing needs asking; Phase 4 loads station netCDF (three dialects) and IMEDS only | §4.9 |
| 56 | Project colors come from a fixed palette (the per-layer override is Phase 6) | §6.1 |
| 59 | Several stations compared at once; needs its own mockup before Phase 5 | §1.3, GM |
| 60, 70 | Tide predictions are a series on each gauge; station layers switch per station type (CO-OPS air gap is its own type; NDBC buoys and fixed stations); harmonic prediction stations without a gauge are their own type, off by default, and subordinate ones stay out; the CLI's `stations list` lists every type and gains `--type` | §5.2, GC |
| 61, 81 | Basemap follows the theme, the user's choice overrides it, no offline basemap; a basemap whose terms forbid this use is dropped | §5.1 |
| 62, 84 | Favorites and recents are per user; no remembered query per favorite | §4.8 |
| 63, 75 | Ctrl K, Ctrl O, Ctrl ⇧ O (Command on macOS); on macOS also a native menu bar | §6.6 |
| 64 | No clustering | §5.2 |
| 65 | Frosted panels with an Auto/On/Off setting | §6.5, GH2 |
| 66, 83 | Non-file drags deferred; dropped folders refused with a message | §4.9 |
| 69 | Real-hardware chart check before Phase 5 | GH1 |
| 72, 85 | QML tested from a C++ harness, no Qt Quick Test; screenshot tests check targeted pixels | §8 |
| 73, 78 | User defaults seed each session's values; snapshot and restore wait for Phase 6, and Phase 4 keeps only the table of which values are per user and which per session | §4.10 |
| 76 | Update check on from first launch; the first-run card says so | §4.11, §6.6 |
| 77 | Qt-free presentation logic in its own layer between `fetch` and `app`, under core's coverage gate | §3.1 |
| 79 | The mockups and the prototype report stay out of the repository; this page stands on its own text | §2.2, §6.6 |
| 82 | Loading progress is a simple count | §4.3 |
| 86 | Storage setting covers the map tile cache only | §5.1 |
| 87 | Settings file read synchronously once in `main()`, the one allowed exception; the final save goes through the background writer | §4.10 |
| 113 | The Data panel's networks are a region › network › type tree, each level collapsible, with a filter and Collapse all; the region level only once a second region's network is installed; Projects above the networks | §4.10, §6.6 |
| 122 | The networks and station types switched on are remembered per user; the defaults and the home-region rule are for a first run, and for a network that is new later | §4.10, §6.6 |

### 0.2 This page's decisions

| # | Topic | Decision |
|---|---|---|
| S1 | Layers | `view` (new, Qt-free) holds presentation rules; `app` holds Qt Core state and orchestration with no Qt Gui, Qml or Quick; `ui` holds QML, map glue and the QML registration of `app` types. Linking and include rules enforce this (§3.3). |
| S2 | QML access | The root window takes `AppState` as a required initial property. Panels take the view-models they use as required properties. The only QML singletons are `Tokens` and `Icons`. |
| S3 | Chain shape | Every kept, cancellable future ends in a GUI-thread stage; `cancelChain()` never crosses a pool stage. CPU work after a fetch is a separate pool task that is dropped by generation and never cancelled through a chain (§3.4, §4.3). |
| S4 | Serial queues | One `providers::SerialQueue` type, shared with the CLI, runs netCDF work and settings writes, one task at a time, with stop tokens (§3.4). |
| S5 | Spatial index | `core::PointIndex`: a static flat k-d tree over Web Mercator (§5.3). |
| S6 | Picking | `view::pick`, a pure function over the same marker-radius table the map style is generated from. QML passes pointer positions, never handles (§5.3). |
| S7 | Station layers | One GeoJSON source per provider, with a boolean property per station type; one style layer per visual kind, filtered by the enabled types (§5.2). |
| S8 | Fetch timeout | A stall timeout (no sign of life for 120 s, injectable), not a fixed deadline (§4.3). |
| S9 | Errors | Selection fetch errors show in the Details panel with its Retry. Toasts are for background events and for actions the user started elsewhere (§4.6). |
| S10 | Plain text | Every text element is a house text component with `textFormat: Text.PlainText`, enforced by a source gate (§3.3). |
| S11 | Icons | Material Symbols addressed by codepoint through a generated `Icons` singleton; the font is subset to the icons used (§7). |
| S12 | Naming | A `QAbstractListModel` subclass ends in `ListModel`. Other view-model `QObject`s are plain nouns (`Selection`, `Query`, `Details`, `MapCamera`). |

---

## 1. Scope

### 1.1 Delivered in Phase 4

1. Layers `view` and `app`, the composition in `ui`, and the provider changes the app needs
   (GP).
2. Station layers per provider and per station type (D70). CO-OPS prediction stations
   without a gauge are added to the catalog (GC). The layers are toggled and counted in the
   Data panel and refreshed in the background (PD §6.7).
3. Selection by click, keyboard, search, favorites and recents. Hover and selection rings
   and labels.
4. The Data panel (D164) and the Details panel: header, headline statistics
   (`core::quick_stats`, `core::residual`), series list, fetch state (count, Cancel, Retry,
   error). Phase 5 fills the chart slot.
5. The design system: tokens, fonts, icons, house controls, color scheme, frosted cards.
6. Settings dialog and store. The USGS key and the Mapbox token go in the keychain (W-K).
7. Search, favorites and recents.
8. Add data for station netCDF and IMEDS (D74), with every entry point and the drop overlay.
9. Basemaps per theme with the user's override (D61), map controls, scale bar, the native
   macOS menu bar (D75).
10. The update check, on from first launch (D76), with plain-text release notes (B23).
11. `metocean-data fetch --progress` (D43, D82).
12. Gates before Phase 5: the chart benchmark on real hardware (GH1, D69), the frost and map
    run (GH2), and the compare mockup (GM, D59).

### 1.2 Deferred

| What | Phase |
|---|---|
| Charts (a `Shape` for the lines and our overlays, D67, D128), the expanded chart (D58), export (PNG, vector PDF D68, CSV, IMEDS, netCDF) | 5 |
| Several stations compared at once (D59) | 5, after GM |
| Options pane of Add data, ADCIRC, D-Flow FM, generic netCDF, HWM files | 6 |
| Pairing (D51, D71), datum shift by hand (D52), skill statistics (D53), HWM layer and classes (D54), project colors overridden (D56) | 6 |
| Sessions: `.movs` (D57), snapshot and restore (D78) | 6 |
| Screen-reader passes on each OS | 6 |
| Tide predictions from a harmonics file (HE §9.2); they join the prediction type of §5.2 | with H9 |
| Non-file drags (D66) | after parity |

### 1.3 What Phase 4 leaves ready

| Seam | Phase 4 provides | Used by |
|---|---|---|
| `app::SeriesListModel` | the selection's series as values, each with label, quantity, unit, datum, color role and visibility | Phase 5 chart model, export |
| Details chart slot | a `Loader`, active while there are data, of `ChartView`, which takes the `Chart` and its panel surface; the chart's content carries the units and the zone | `docs/chart-design.md` §7.1 |
| `ModalHost` | an in-window modal with a scrim, Escape and focus return | expanded chart (D58) |
| `view::StationRef` | the identity of anything selectable on the map | D59 compare, Phase 6 layers |
| `app::ProjectLayerListModel` | project layers of stations or of marks, with the user's settings, visibility and payload | Phase 6 model and HWM layers |
| `core::PointIndex`, `core::distance` | the index and the distance that pairing will use | Phase 6 pairing |
| `app::AddData` | detection, per-file status, the silent-add rule | Phase 6 options pane |
| Per-user / per-session table (§4.10) | which value belongs where | Phase 6 session format |
| `Tokens` | series colors, the 8-class HWM ramp, the project palette | Phases 5 and 6 |

`Selection` holds a single `std::optional<view::Selected>`, a station or a high-water mark; the
stations compared are `CompareSet`'s.

---

## 2. Facts this page rests on

### 2.1 APIs (checked 2026-12-15)

Checked against the installed Qt 6.11.3 (`~/Qt/6.11.3/gcc_64`) and against maplibre-native-qt
at the pinned commit `c3485f3a` (library 4.0.0). MapLibre paths are given relative to that
repository; "qmltypes" means a module's `plugins.qmltypes`.

| Fact | Where |
|---|---|
| `import MapLibre.Location 4.0` provides `Style` (attached `MapLibre.style`), `SourceParameter`, `LayerParameter` (`layout`, `paint`, `setLayoutProperty`, `setPaintProperty`), `FilterParameter` (`expression`) and `ImageParameter` (`source`). There is no `queryRenderedFeatures` and no feature state. | `QMapLibre/map.hpp` (no match); the plugin's qmltypes |
| A GeoJSON source forwards only `data`, so the cluster options never reach MapLibre. A `QString` value is transcoded with `toUtf8()` on the GUI thread; a value starting with `:` is read as a Qt resource. | `src/core/style/source_style_change.cpp:51-63` |
| `addImage(id, QImage)` takes no pixel ratio and has no SDF flag. | `src/core/style/image_style_change.cpp:31` |
| Style changes queued on the GUI thread are applied during the scene-graph sync, while the GUI thread is blocked. | `src/location/qgeomap.cpp:140-141, 379-387` |
| On every style load (`MapChangeWillStartLoadingMap`), every parameter is queued again and re-applied, sources included. A basemap switch therefore re-parses every GeoJSON source. | `src/location/qgeomap.cpp:467-487` |
| Plugin parameters: `maplibre.api.provider`, `.api.base_url`, `.api.key`, `.map.styles` (each style becomes a map type), `.cache.memory`, `.cache.directory`, `.cache.size`, `.items.insert_before`, `.client.name`, `.client.version`. | `src/location/qt_mapping_engine.cpp:86-95` |
| Qt Location `Map` has `toCoordinate`, `fromCoordinate`, `visibleRegion`, `activeMapType`, `supportedMapTypes`, `maximumTilt`, `bearing`, `tilt` and `mapReady`. `MapView` adds two `DragHandler`s (one of them tilts), a `PinchHandler` and a `WheelHandler`. A map's `plugin` is set once. | `qml/QtLocation/plugins.qmltypes`; `qml/QtLocation/MapView.qml:128, 166` |
| `QQuickWindow` has `rhi()`, `swapChain()`, `graphicsApi()`, and the signals `sceneGraphInitialized`, `sceneGraphInvalidated`, `beforeFrameBegin`, `afterFrameEnd` and `frameSwapped`. GPU timings come from `QRhiCommandBuffer::lastCompletedGpuTime()` when `QQuickGraphicsConfiguration::setTimestamps(true)`. | `QtQuick/qquickwindow.h:148-193`; `QtGui/6.11.3/QtGui/rhi/qrhi.h:1763`; `QtQuick/qquickgraphicsconfiguration.h:38` |
| `QRhi::driverInfo()` and `QRhiDriverInfo::CpuDevice`. On OpenGL, llvmpipe reports `UnknownDevice` (seen in the prototype), so the device name has to be checked as well. | `qrhi.h:1818, 1990` |
| `QStyleHints::colorScheme` can be written and reset (`unsetColorScheme` writes `Unknown`); writing it only asks the platform. `QAccessibilityHints::contrastPreference` exists from 6.10. Qt 6.11 has no reduced-motion hint. | `QtGui/qstylehints.h:57-60, 104-106`; `QtGui/qaccessibilityhints.h` |
| `Accessible` has `role`, `name`, `labelledBy` and `announce(message, politeness)` (6.8). | `QtQuick/6.11.3/QtQuick/private/qquickaccessibleattached_p.h:56-61, 244` |
| `QTest::keyClick` and the mouse helpers call `qApp->processEvents()`. | `QtTest/qtestkeyboard.h:46`, `qtestmouse.h:128, 202` |
| `QFuture<void>` converts implicitly from any `QFuture<U>`. `then(context, f)` runs on the context's thread and is dropped if the context dies. `unwrap()` cancels the nested future only if the outer one was cancelled before the nested one was taken. | `QtCore/qfuture.h:47-55, 142`; `qfuture_impl.h:837-885` |
| `QPromise::isCanceled()` is a poll. `QtConcurrent::task(f).withPriority(p).onThreadPool(pool).spawn()`. | `QtCore/qpromise.h:80`; `QtConcurrent/qtaskbuilder.h:27-39` |
| `QML_FOREIGN`, `QML_NAMED_ELEMENT`, `QML_UNCREATABLE`, `QML_VALUE_TYPE` and `QML_STRUCTURED_VALUE` are defined in the header-only `QtQmlIntegration`. `qt_extract_metatypes(target)` writes a target's metatypes and exposes them through `INTERFACE_QT_META_TYPES_BUILD_FILE`. A QML module's type registrar reads the metatypes of the targets it links (`--foreign-types`). | `QtQmlIntegration/qqmlintegration.h:76-83, 177`; `lib/cmake/Qt6Core/Qt6CoreMacros.cmake:1352`; `lib/cmake/Qt6Qml/Qt6QmlMacros.cmake:4294-4297` |
| A Templates `MenuBar` exists (6.7). Since 6.8 a Controls `MenuBar` is native where the platform supports it; `Qt::AA_DontUseNativeMenuBar` turns that off. | Templates qmltypes; `QtCore/qnamespace.h:449`; doc.qt.io `qml-qtquick-controls-menubar.html` |
| `QSettings` is reentrant: separate objects on different threads may use the same file. `status()` reports access and format errors. | `QtCore/qsettings.h:40, 117`; doc.qt.io `qsettings.html` |
| A modal in-window popup blocks drops onto items beneath it. A `DropArea` parented to `Overlay.overlay` with a high `z` receives every drop and takes no mouse or key input. | Prototype (drops injected with `QWindowSystemInterface::handleDrag`/`handleDrop`) |
| CO-OPS `stations.json?type=tidepredictions` lists 3,502 stations: 1,260 harmonic (R) and 2,242 subordinate (S). Every record has `name`, `lat` and `lng`. The 238 water-level gauges marked tidal are type R. A subordinate station serves high and low waters only, which `core::offered` refuses at every interval. | PD §1.1; `tests/fixtures/io/coops_metadata/stations_tidepredictions.seed`; `src/core/include/mov/core/provider/capabilities.hpp:114-121` |

### 2.2 Prototype measurements (llvmpipe, 1600 × 1000, not in the repository)

| Subject | Measured |
|---|---|
| The basemap alone | 39–47 ms per frame while panning and zooming |
| 17,000 circles plus 3,000 symbols as style layers | about 9 ms extra per frame; 45,000 features about twice that, 160,000 about six times |
| 2,000 `MapQuickItem`s | more than twice the cost of 20,000 style-layer features, growing per item |
| GeoJSON for 20,000 features | built in 21 ms, 3.2 MB |
| Installing or replacing a source | one long frame for the parse: about 0.1 s at 20,000 features, 0.25 s at 45,000, 2 s at 160,000; layers visible about 0.25 s after the hand-over |
| Hit-test, hash grid over Web Mercator cells | 1–2 µs per query for the nearest feature within 8 px |
| Selection as a one-feature source with a ring layer | on screen within about 0.2 s (polled every 0.1 s); a `FilterParameter` on the big source works too and is no faster |
| Frosted cards, one blur per card | 14, 24 and 26–38 ms extra for 1, 3 and 5 cards |
| Frosted cards, one shared quarter-resolution blur | 10–18 ms extra, whatever the number of cards; 1/8 resolution is no cheaper, 1/2 and full resolution cost 7–14 ms more. It looks no different from full resolution. |
| Opaque cards | 4–5 ms for five (text and shadows) |
| Color scheme | `Unknown` under xcb without a desktop, on the offscreen platform, and with GNOME or KDE but no D-Bus |

---

## 3. Layering

### 3.1 The layers

```text
core <- io <- fetch <- providers <- view <- app <- ui        cli: core, io, fetch, providers
Qt-free: core, io, fetch, view    app: Qt Core and Concurrent (+ QtKeychain)    ui: the rest
```

`view` comes after `providers` in `MOV_LAYERS` and is listed in `MOV_QT_FREE_LAYERS`. The
Qt-free check is transitive (`cmake/Layering.cmake`, `_mov_find_violations`), so `view` cannot
link `providers` either: it depends only on `core`, `io` and `fetch`. Its place after
`providers` in the list only lets `app` link it, which still fits D77's "between `fetch` and
`app`". Nothing below `view` may link it. The CLI's allowed list does not include it, so a
design change never touches what the CLI links (D77).

| Layer | Phase 4 content |
|---|---|
| `core` | the station-type table and `station_types` (§5.2; shared with the CLI's `--type`), `PointIndex`, Web Mercator, `distance` and `initial_bearing` (§5.3), `make_request` and `QueryProblem`, default product orders (CO-OPS product and datum, USGS parameter, NDBC column) |
| `io` | `format_point_features`, a GeoJSON writer (§5.2). The CO-OPS prediction-list parser keeps name and position (GC). |
| `providers` | GP: `SerialQueue` (§3.4); `keep` and `KeptChain` (rule 2 as a type) and `run_guarded`, from `src/cli/qt/session.hpp:79-103`; cache hits finished on the Network's thread; `CatalogStore::refresh` reworked (§4.5) |
| `view` | `StationRef` and `LayerId`; each type's default visibility (§5.2); the marker radius table, the station-layer table and `pick` (§5.3); `build_station_payload` and `build_project_payload` (§5.2); time-range presets; CO-OPS product menu rows; palette slots; `resolve_dark` and `frosting_enabled` (§6); `parse_user_settings` and `serialize_user_settings` (§4.10); the watchdog decision (§6.5) |
| `app` | composition objects and view-models (§4), `SettingsStore`, `SettingsWriter`, `SecretStore`, `Clock` and timers, search folding, messages |
| `ui` | QML modules `MetOceanViewer.Design` and `MetOceanViewer`; the composition function; font registration; `QML_FOREIGN` registrations; map glue (sprite files and `GlyphSprite`, style expressions, `css()`); the renderer's facts and, with G8, the frame watchdog |

The packaged-`proj.db` startup step, which `ui` and the CLI each had, lives in `io`
(`io::use_projection_data_dir_if_present`), not in `app` as revision 2 planned: the CLI calls
it too, and the CLI may not link `app`. Each executable still finds its own packaged directory
from its own identity constants.

Rule for reviewers: a function that needs no `QObject`, signal or Qt type goes down. Domain
rules go to `core`; presentation rules go to `view`. `app` converts, schedules and holds
state.

### 3.2 QML registration

`app` headers carry no QML macros and do not include QtQmlIntegration. A type that needs QML
registration has to see the QML integration macros, and the registrar has to run in a QML
module. Keeping both in `ui` lets `app` and its tests build against Qt Core alone. `ui`
registers each exposed type with a foreign declaration compiled into the `MetOceanViewer`
module:

```cpp
// src/ui/qml_types/app_types.hpp (in qt_add_qml_module SOURCES)
struct SelectionForeign {
  Q_GADGET
  QML_FOREIGN(mov::app::Selection)
  QML_NAMED_ELEMENT(Selection)
  QML_UNCREATABLE("Created by the composition")
};
```

The registrar finds `mov::app::Selection` in `mov_app`'s metatypes:
- `src/app/CMakeLists.txt` runs `qt_extract_metatypes(mov_app)` (with `AUTOMOC`);
- `mov_ui_qml` links `mov_app`, which gives the registrar `--foreign-types`.

Value types crossing into QML are `Q_GADGET`s in `app`, registered in `ui` with
`QML_FOREIGN`, `QML_VALUE_TYPE` and `QML_STRUCTURED_VALUE`:
- `GeoPoint{lat, lon}`;
- `ViewBox{GeoPoint northWest, GeoPoint southEast; double widthPx, heightPx}`.

QML writes them as `({lat: c.latitude, lon: c.longitude})`. Nothing in `app` takes a
`QGeoCoordinate` or four loose doubles.

G0 proves the pattern on one object type and one value type, qmllint clean at
`MaxWarnings=0`, before anything else is built on it.

### 3.3 CMake and gates

- `mov_add_module(view …)`, Qt-free, under the 90 % gate of `src/core`, `src/io` and
  `src/fetch`.
- `mov_add_module(app … PUBLIC_LINK mov::providers mov::view Qt6::Core PRIVATE_LINK
  Qt6::Concurrent Qt6Keychain::Qt6Keychain)`. App tests construct a `QCoreApplication` and
  link only Qt Core and Concurrent (and QtKeychain, for the keychain tests of §4.12).
  QtKeychain links Qt DBus on Linux, which the link rule below allows.
- **Link rule.** `Layering.cmake` gains a per-layer list of forbidden Qt modules, matched
  like the existing tokens: `MOV_LAYER_app_QT_FORBIDDEN Gui Qml QmlIntegration Quick
  QuickControls2 QuickTemplates2 Location Positioning Widgets`. Each pattern is
  anchored to a whole module name (`^Qt6?::Qml$`, `Qt6Qml(\.|$)`, …), so `Qml` never matches
  `QmlIntegration` by prefix. A case in `tests/cmake/layering` links `Qt6::Qml` into an `app`
  target and must fail the configure.
- **Include rule.** `CheckQtFreeSources.cmake` becomes `CheckQtIncludes.cmake`. It still
  rejects every Qt include in the Qt-free layers. For `app` and `tests/app` it is an
  allow-list: a module-qualified include `[<"](Qt[A-Za-z0-9]*)(/|[>"])` fails unless its whole
  module name is in `MOV_LAYER_app_QT_ALLOWED` (`Core`, `Concurrent`), so `QtQmlModels` and
  `QtCoreXyz` fail too. Class headers such as `<QColor>` need no rule: their directories are
  not on `app`'s include path, so they fail to compile. `tests/cmake/qt_include` gains an
  `app` case. The `app_qt_includes` test is a text scan and runs in every build.
- **`view` and `providers`.** `MOV_LAYER_view_MAY_NOT_LINK providers` names the rule the
  Qt-free check implied. A layer's pattern also covers its suffixed targets (`mov_ui_qml`,
  `mov_ui_qmlplugin`, `mov_cli_qt`). `mov_app_tests` and `mov_test_manual_time` are held to
  `app`'s link rule.
- **`qml_plain_text`** (S10, with a `_rejects_violations` twin):
  - Outside `src/ui/qml/design/`, it rejects any element whose type is exactly `Text`,
    `Label`, `TextEdit` or `TextArea` (matched as `(^|[\s{:;])(Text|Label|TextEdit|TextArea)\s*\{`;
    `TextLabel {` and `T.Label {` do not match).
  - Everywhere, it rejects `Text.RichText`, `Text.StyledText`, `Text.MarkdownText` and
    `Text.AutoText`.
  - Inside the design directory, each text element's block must set
    `textFormat: Text.PlainText`. `Text` defaults to `AutoText`, which renders markup it
    detects.
  - The script matches braces, like the other source gates.
  - As built (`cmake/CheckQmlPlainText.cmake`), stricter than the above. It reads every
    `.qml` file under `src/ui`, not the test probes in `tests/ui/qml`, and tokenizes
    rather than matching lines: comments and string and template literals are skipped, an
    element is a name followed by `{`, and "its block" means the element's own braces.
    - Text types are rejected outside the design directory qualified or not (`T.Label`,
      `Q.Text` under `import QtQuick as Q`).
    - Outside it, the name `textFormat` itself is rejected.
    - Markup formats are rejected under any qualifier (`Qt.RichText`, `Label.StyledText`).
    - Inside it, every `textFormat`, in a `PropertyChanges` too, must be followed by
      `: Text.PlainText`.
    - A brace that does not match is reported. A JavaScript regular-expression literal
      with a brace unbalances the file; write it as `new RegExp(...)`.
    - It keeps the house controls in force (G4a). Outside the design directory, an import
      of `QtQuick.Controls` or a style of it must be qualified (`as Basic`): unqualified,
      Qt's `Button`, `CheckBox`, `TextField` and `ToolTip` and the house ones share names
      and the later import wins. The design directory imports `QtQuick.Templates`, never
      `QtQuick.Controls`. The attached `ToolTip` (`ToolTip.text`) is rejected everywhere:
      it makes the engine's shared Basic tooltip, which shows `AutoText`.
    - Scope: elements written in our QML. A control's own text (a Basic Dialog's
      `title` `Label`, a Basic Button's label) is not QML we write. The run-time check
      covers it: `mov::test::non_plain_text_items` (`mov/test/plain_text.hpp`) walks a
      loaded scene and reports every `QQuickText` or `QQuickTextEdit` whose `textFormat` is
      not `PlainText`. Every `QuickHarness` runs it when destroyed, and the main window's
      GUI test runs it over the whole window. It is a snapshot of the items created by
      then: a test of a control with a lazy Loader or delegates fills it first. It also
      walks the popups declared in every item it reaches, so a closed popup, one in a
      delegate and one shown in a window of its own are seen. Of
      the objects only the engine holds, it sees only the attached `ToolTip`'s instance,
      and it runs in tests only. It has no allow-list: G4a replaced the last Basic text in
      the app's QML. The top bar's button is a house `Button`, and the About dialog is a
      `DialogFrame`: a Basic `Dialog` makes its title `Label` even when `header` is
      replaced.
- Existing gates also cover the new code: `no_blocking_calls`, `no_ignore_ssl_errors`,
  clang-tidy, `all_qmllint`, `qml_format`.

### 3.4 Threads and executors

| Thread | Runs |
|---|---|
| GUI thread | all `app` state, every view-model, the `Network` and every provider `fetch` (PD §6.4), QML |
| global pool | payload builds, display derivation of fetched series, search (if G11's measurement says so), sprite encoding and writes, catalog reads and settles inside providers |
| netCDF queue (`SerialQueue`) | `io::detect_file`, every netCDF read and an export's netCDF write; netCDF-C is not thread-safe (`src/io/include/mov/io/netcdf/file.hpp:8`) |
| settings queue (`SerialQueue`) | `QSettings` writes and `sync()` |
| keychain thread (a `QThread` with its own event loop, one per process) | every QtKeychain job and the plain-text fallback's file I/O (§4.12) |
| render thread | MapLibre (style changes applied during sync), shaders, watchdog timestamps (§6.5) |

Values cross threads by move. Shared immutable data crosses as `shared_ptr<const T>`: catalogs,
payloads, raw fetched series. No `QObject` pointer crosses.

Three chain rules, checked in review and pinned by the stress tests of §8:

1. **CPU work is a pool task**: `QtConcurrent::run` or `then(QtFuture::Launch::Async, …)`,
   never a GUI-thread continuation.
2. **A chain that is kept so it can be cancelled is a provider head and one GUI-thread
   stage**, and only `KeptChain::cancel()` cancels it, only while it is unfinished. The types
   enforce it (`mov/providers/chain.hpp`): a provider fetch, a cache hit and a catalog build
   return a `Head<T>`, which finishes on the Network's thread; `keep(head, context, f)`
   attaches the one stage and returns a move-only `KeptChain`, the only thing that cancels.
   Its precondition, checked with `qFatal`: the head, the context and the caller share one
   thread, so every link finishes on the thread that cancels. A default `KeptChain` holds
   nothing; destroying or assigning one cancels nothing. Nobody calls `cancelChain()` or
   `cancel()` on a head directly. A pool stage is never part of a chain that is cancelled:
   `run_guarded` on the pool and a SerialQueue's `Posted` are not heads, so no chain on them
   can be kept. Work after the stage is a new task, dropped by generation.
3. **After a `then(context, …)` stage attach only plain `then`**: never `onCanceled`, and
   never `whenAll`/`whenAny` over such futures. Destroying the context cancels the stage's
   future, and Qt 6.11.3 then runs those handlers on the half-destroyed context (G6 found
   it: `CatalogRefresher` destroyed with a refresh in flight). To hear a pool future's
   value or its cancel, an owner holds a `QFutureWatcher` on it, which dies with the owner's
   members, as `CatalogRefresher` does for `CatalogRefresh::settled`.

Rule 2 avoids Qt 6.11.3's `cancelChain()` hang: a continuation attached to a head that had
already finished keeps a link to the head after it is freed, and `cancelChain()` locks a
mutex in the freed block (QTBUG-151272, fixed for Qt 6.12). GP found the root cause and
showed the rule sufficient, also against a cross-thread race in `cancelChain()` that Qt
still has (PD §6.4).

**`SerialQueue`** (providers, GP; replaces the CLI's one-thread writer pool,
`src/cli/qt/runner.cpp:142-150`):
- `SerialQueue(OnDestroy, thread_name)`: both required. `OnDestroy::drain` runs what is
  still queued at destruction (the settings writer, the CLI's writer); `OnDestroy::cancel`
  cancels it and the running task (the netCDF queue). The name is the worker thread's, so
  the two queues are told apart in a debugger.
- `post(Priority, F) -> Posted<T>{QFuture<T> result; TaskStop stop}`, where `F` is
  `T(core::StopToken)`, noexcept. The token polls the task's `QPromise::isCanceled()`; io
  readers take it through `ReadContext::stop`. `T` is void or has a noexcept move.
- `TaskStop::cancel()` stops that one task, under the queue's mutex: a task still queued is
  taken out and its future finishes cancelled at once, without waiting for the worker; the
  running task is cancelled only if it is that task, and sees it at its next poll; a
  finished task, or a queue that is gone, is left alone. `drop_if_queued()` takes the task out
  only while it is queued, and says whether it did: for a task whose value must not be lost once
  it runs (an export's write). `result.cancel()` also reaches the
  token, but a queued task then waits for the worker to drop it.
- The queue keeps its own pending tasks, in a deque under its mutex. One worker runnable,
  made once, on the queue's one-thread pool (threads never expire) takes the next task when
  it finishes one, so the deque drains without the event loop. A `High` task goes after the
  earlier `High` tasks and before every `Normal` one (file detection); each priority is FIFO.
- `clear()` cancels every task not yet running (the settings writer before its final
  snapshot). `cancel_all()` also cancels the running task, under the same lock. The owner
  calls them; the queue cancels nothing on its own, except as `OnDestroy::cancel` says.
- A task's value is added in the worker's finish step, after the task is no longer the
  running one. So a future that finished with a value is never cancelled, and a stop that
  lands while the task runs leaves it cancelled with no value. If adding the value throws,
  the process ends (`qFatal`): loud, not a silent cancel.
- `run_guarded` turns a throw into a value.
- The destructor first marks the queue closing under its mutex; a later `post()` (from a
  task reposting itself, or another thread) returns a future already finished cancelled.
  Then it applies `OnDestroy` and joins: the destructor of the queue's `QThreadPool` member
  waits for the worker, as in the CLI's runner (`src/cli/qt/runner.cpp:142-150`).
- Thread rules (in the header): never destroyed from its own thread (`qFatal`); a
  `SerialQueue&` is not captured by a pool stage or a context-less continuation that can
  outlive the owner. A failed OS thread start is silent in Qt (as for the global pool):
  the queue and its destructor then hang. What still terminates in its noexcept frames is
  Qt's continuation dispatch inside `QPromise::finish()`.
- Progress is the task's state (queued, running, done), which D82 needs; `post()` has no
  progress channel.

**Teardown order** (after `exec()` returns; the engine, then `AppState`, then
`AppServices`, §4.1). `AppServices`' header (`src/app/include/mov/app/app_services.hpp`)
states the order; this is the same list:
0. **`Export` raises its stop flag** (in its destructor, as `AppState` goes), and waits for nothing.
   Whether to ask the user is settled earlier, as the window closes or at a log out (decision
   129, `docs/chart-design.md` §6.4). A file being written on the pool or the netCDF queue stops at
   the writer's next poll, and the file it was to replace stays as it was. An image is made on a
   pool of its own, `CompositionRoot::image_pool_`, a member declared before `state_`. That pool
   joins right after `AppState` is gone. So its task, which uses fonts, ends before
   `~QGuiApplication` removes them. A paint polls the stop every few strokes.
1. **Both queues' shutdowns start, in the destructor's body,** so neither waits behind the
   other's join. The netCDF queue cancels every task (`NetcdfQueue::cancel_all()`); the
   running read stops at its next poll. The settings writer (`SettingsWriter::shut_down()`)
   stops the debounce timer, `clear()`s the queued writes (not the running one) and enqueues
   the final snapshot (D87) when the file needs it (§4.10).
2. **The members, in reverse order of declaration:** the update check and the data providers
   (handles on the `Network`), the catalog store, then the `Network`, which shuts its jobs
   down (exchanges aborted, heads cancelled) before its transport goes (PD §6.4).
3. **The netCDF queue joins** (`OnDestroy::cancel`): it waits for the running read's next
   stop poll. A read blocked inside netCDF-C (a hung network mount) never polls, so the join
   is unbounded then; accepted for now. A sprite write (`store_sprite`, §5.5) on the global
   pool has no timeout either: on a hung cache mount it blocks its pool thread, and
   `~QCoreApplication`'s join of the global pool with it; accepted with the netCDF case.
4. **The settings queue joins** (`OnDestroy::drain`): it runs the final write, then returns.
   Nothing cancels that write.
5. **The keychain thread stops** in `~QCoreApplication` (`qAddPostRoutine`), after
   `AppServices` is gone: its queue drains for at most 2 s, the join waits at most 2 s more,
   and what is left is cancelled; a thread inside a blocking keychain call is left running
   (§4.12). The `SecretStore` member has nothing to stop.

**Blocking and the house rule.** D87's settings read in `main()` is the one blocking I/O while
the app runs. The queue joins happen in teardown, after the event loop has returned, with no
window and no GUI work pending, so they are not GUI-thread waits in the sense of the house
rule. The `no_blocking_calls` gate (`cmake/CheckBlockingCalls.cmake`) still passes:
- it rejects any `waitFor[A-Z]…` call (so `QThreadPool::waitForDone`), `.wait(`,
  `QFutureSynchronizer` and the like at any call site in `src/` and `tests/`;
- the join is the implicit destructor of the `QThreadPool` member, so no such call site
  exists in `providers`, `app` or `ui`.
- one call site is allowed: the keychain thread's join (§4.12), a `QThread::wait()` on the
  line of `src/app/keychain_thread.cpp` marked `// gate: thread-join` (the gate fails
  unless exactly one line there is marked). It runs in `~QCoreApplication`, after the
  event loop has returned, with a deadline: at most 4 s with the queue's drain.

Consumers of a queue's future attach `then(context, …)` or `then(QtFuture::Launch::Async, …)`
and never cancel through a chain: they stop the task with its `TaskStop`.

**A bounded exception: the map plugin reads sprites on the GUI thread.** MapLibre Native Qt
loads an `ImageParameter`'s file with `QImage(path)` on the GUI thread
(`core/style/image_style_change.cpp` at c3485f3a), when the path changes and on every style
reload (a theme or basemap switch). G7a writes the files on the pool (§5.5), but this read
and PNG decode stay on the GUI thread: three files of a few hundred bytes each from the
local cache directory, so bounded; a cache directory on a network mount is the risk. The
alternative, handing the plugin a `QImage` through its C++ API instead of a path, is the
owner's call (§11); not built.

---

## 4. Application objects

### 4.1 Composition, ownership, wiring

`ui::run_application(argc, argv)`, called by `main()`, composes the application:

```text
graphics API; QGuiApplication; read settings (D87); fonts
AppServices  (owner; seen only by run_application)
  Clock + TimerSource, SettingsStore, SettingsWriter(SerialQueue), SecretStore,
  NetcdfQueue(SerialQueue), Network(QnamTransport), Coops/Usgs/NdbcProvider,
  CatalogStore, UpdateCheck
MapboxTokenCheck (ui::MapboxProbe, or OfflineMapboxTokenCheck; the root's MapboxCheckChoice)
FrameTimerSource (the chart's turns: §4.11)
AppState     (composition only: owns the view-models, holds no logic)
  Appearance, NotificationListModel, StationLayers, ProjectLayerListModel, MapCamera,
  MapboxSetting, MapSettings, Selection, DisplaySetting, Query, MapScale, SelectionFetch,
  Details, Compare, StationsHere, AlsoHere, MapPointer, Hover, HwmPlotPanel, MapMarks, Export, QuitGuard,
  CatalogRefresher, CatalogStartup, FirstRun, Favorites, Recents, StationSearch,
  ReleaseCheck, SettingsPage, SidePanelState, UsgsKeySetting, AddData
Compare      (composition only, owned by AppState)
  CompareSet, CompareData, CompareUndo, CompareChartFeed, ComparePanel, CompareAnnouncer
QQmlApplicationEngine (setInitialProperties: appState) -> Main.qml
```

- **Graphics API first.** Qt requires `QQuickWindow::setGraphicsApi` before the first
  `QQuickWindow`. `run_application` and the Qt tests' `main()` call `select_graphics_api()`
  before the `QGuiApplication`, as Qt's documentation advises ("early in their main()").
- **`ui::CompositionRoot`** holds `AppServices`, `AppState` and the engine as members.
  `AppState`'s constructor takes `AppStateServices{.clock, .timer_source, …}`: references into
  `AppServices`, which the root passes. A service joins that struct when the first view-model
  needs it. `load_main_window()` returns `expected<QQuickWindow*, QString>` and refuses a
  second call. `run_application` reads `select_graphics_api(); QGuiApplication;
  prepare_process();` then `run_requested_self_test(mode)` or `run_main_window()`; both end in
  the application's one `exec()`.
- **Destruction order:** first the engine, then `AppState` (the view-models), then
  `AppServices`, whose teardown is §3.4's list.
- **The injection seam** is `CompositionRoot(AppServicesOptions, MapboxCheckChoice)` (G5,
  G7d): the settings file, the catalog cache directory, the transport factory and what the
  application's clock starts at (`clock_start`: the computer's time, or the day of the recorded
  data that a test shows), as `cli::qt::RunnerConfig` does for the CLI, and how the Mapbox token
  is checked, which has no default (`MapboxApi` for the application, `NoMapboxCheck` for the
  self-test and most tests; §5.1). `AppServicesOptions::for_user()` is the application's
  (`settings.ini` in `QStandardPaths::AppConfigLocation`, `CatalogStore::default_cache_dir()`,
  `QnamTransport`). It reads no file: constructing a user-scope `QSettings` only to ask its
  file name would read the INI files; `in_directory(dir)` puts both
  files in a scratch directory, for the render self-test and the tests, which must not touch
  the user's. The clock itself and the timer source are not injected yet: the first test that
  needs a `ManualTime` behind the real window adds them.
- **Cancellation on destruction:** a view-model's destructor does not need `cancelChain()`.
  Destroying the context drops its continuations, and the `Network`'s destruction cancels
  the jobs.
- **`AppState` keeps its plan name** (plan §2.3). It is composition only: each view-model is
  built with references to just the services it uses, never to `AppServices`.
- **Tests** build any subset with a `FakeTransport`, a manual clock and scratch directories.
- **Startup owner:** `CatalogStartup::start()` (§4.5). `ui` calls it once the window has
  swapped its first frame (`frameSwapped`, queued to the GUI thread), so a window that never
  renders never loads a catalog or sends a request.
- **`CatalogRefresher`** runs the station-list refreshes all session (§4.5). It is separate
  from `CatalogStartup`, which runs once and ends at `ready()`: a refresh has state of its own
  (one per provider, its stall timer, its progress for Settings) and is started by the user
  long after the startup is done.

Wiring (each row: who calls or signals whom; the graph is acyclic except the two writes
marked ★ and ★★):

| Source | Signal or call | Consumer |
|---|---|---|
| `CatalogStartup`, `CatalogRefresher` | `install<P>(layer)` | `StationLayers` |
| key step (`stored_usgs_key`), Settings | `UsgsKeySink(key)`: `set_usgs_key`, logged | `Network` |
| `CatalogStartup` | `refresh<P>(background)` for each stale catalog | `CatalogRefresher` |
| `CatalogStartup` | `ready()` | `ReleaseCheck` (`start()`) |
| `StationLayers` | `installed(source)`; its `LayerSource`'s `geoJsonChanged` (QML, one per provider: `source(token)`) | `StationSearch` (rows made again: results, favorites and recents resolved); map glue (the source) |
| Settings › Data sources | `refreshNow()`, `cancel()` | `CatalogRefresher` |
| `CatalogRefresher` | `post(Toast)` (requested refreshes) | `NotificationListModel` |
| QML map | `setView(ViewBox)` | `MapCamera` |
| `MapCamera` | `settled()` (debounced, §5.4); `settled_view()` | `StationLayers` (`set_count_box`, in-view counts) |
| QML map | `tapAt(point, modifiers, press, tapCount)`, `hoverAt(point)`, `hoverExited()` | `MapPointer` |
| `MapPointer` | `select(ref)`; with Shift `toggle(ref)`; `open_at(ref)` | `Selection`; `CompareSet`; `StationsHere` (§5.5) |
| `StationSearch` | `add(ref)` (Shift+Enter) | `CompareSet` |
| `Selection` (`changed`, `revealRequested`), `Hover` (`changed`), `StationLayers` (`installed`), `StationLayers` (`countsChanged`), `ProjectLayerListModel` (`layersChanged`), `CompareSet` (`added`, `removed`) | marks recomputed | `MapMarks` → ring sources, labels, the compared stations' source, `flyRequested` (QML) |
| `StationSearch`, favorites, recents, project rows | `select(ref)` | `Selection` |
| `Selection` | `changed` | `Query` (menus, defaults), `SelectionFetch`, `Recents` |
| `Selection` | `revealRequested` (a station chosen from search, favorites or recents) | `MapMarks` (fly-to), `Recents` (first, even when already selected) |
| `StationLayers` | `installed(noaa_coops)` | `Query` (relists the selected CO-OPS station) |
| `StationLayers` | `installed(source)` | `CompareSet` (relists its members), `ComparePanel` (names its rows again) |
| `Selection` | `changed` | `ComparePanel` (the candidate row) |
| `CompareSet` | `added`, `removed`, `shownChanged`, `highlightedChanged` | `ComparePanel` (its rows, the candidate) |
| `CompareData`, `CompareChartFeed` and its `Chart` | `stateChanged`, `rangeChanged`; `measureChanged`; `contentChanged` | `ComparePanel` (the rows' words, the title, the unit) |
| `CompareSet`, `CompareData` | `added`, `removed`, `letIn`, `addRefused`, `takenOut`, `layerForgotten`, `cleared`, `restored`; `stateChanged` | `CompareAnnouncer` → `ComparePanel::announced` (QML) or `NotificationListModel` |
| `CompareSet` | `added`, `removed`, `choiceChanged` | `CompareData` (its members' fetches, on the next turn) |
| `DisplaySetting` | `changed` | `Details`, `CompareData` (they display what they hold again) |
| `CompareData` | `stateChanged`, `rangeChanged` | `CompareChartFeed` (the lines, the window) |
| `CompareSet` | `added`, `removed`, `shownChanged` | `CompareChartFeed` (the span, the lines, all flags to its `Chart`) |
| `DisplaySetting`, `StationLayers` | `changed`; `installed(source)` | `CompareChartFeed` (the zone, the lines' names) |
| `CompareChartFeed`'s `Chart` | `visibilityChanged` (the chart's legend) | `CompareChartFeed`, which calls `CompareSet::set_shown` ★★ |
| `CompareData` | calls `CompareSet::adopt(id, station, SiteSeries, now)`; reads `Details::state()` (the seed) and `ProjectLayerListModel::find` (a project station's data) | `CompareSet` (USGS menus; emits nothing) |
| `ComparePanel` | `add(ref)`, `remove(id)`, `set_shown(id, shown)`, `highlight(id)` | `CompareSet` |
| `ComparePanel` | `clear()`, `undo()` | `CompareUndo` |
| `CompareUndo` | `clear()`, `put_back(kept)`; `set_range` | `CompareSet`; `CompareData` |
| `CompareSet`, `ProjectLayerListModel`, `StationLayers` | `added`; `removed(id)`; `installed(source)` | `CompareUndo` (the offer ends, loses the layer's stations, relists the choices) |
| `CompareUndo` | `offerChanged` | `ComparePanel` (the emptied card's words) |
| `ComparePanel` | `set_measure`; `retry(id)`, `cancel(id)`, `set_range` | `CompareChartFeed`; `CompareData` |
| `ComparePanel` | `start_with(choice)`, then `select(ref, fly_to)` | `Query`, `Selection` (a member's Details) |
| `ProjectLayerListModel` | `removed(id)` | `Selection`, `CompareSet` (`forget_layer`) |
| `Query` | `requestEdited` (user edits; a CO-OPS catalog that changes the selected station's choice) | `SelectionFetch` |
| `Query` | `displayChanged` (NDBC column) | `Details` (displays again) |
| `Query` | `fetchAsked` ("Fetch range") | `SelectionFetch` |
| `SelectionFetch` | calls `Query::adopt(id, SiteSeries)` ★ | `Query` (USGS menus; emits neither signal) |
| `SelectionFetch` | `started`, `progressed`, `outcome`, each with its generation | `Details` |
| `Details` | `retry()`, `refresh()`, `cancel()` | `SelectionFetch` |
| any view-model | `post(Toast)` | `NotificationListModel` |
| `Appearance` | `dark`, `reduceMotion`, `frosted` | `Tokens` inputs (bound once in `Main.qml`; `frosted` from G8) |
| `ui::tell_renderer` | whether the renderer is a GPU | `Tokens.motion` (through `Main.qml`, §6.7) |
| `StationLayers`, `ProjectLayerListModel` | payload changes | map glue (ui) |

★ `Query::adopt` installs the USGS series menu and chooses its series (`core::usgs::default_series`,
or the user's series on a second adoption). It does not emit `requestEdited`, so no edge returns
to `SelectionFetch`. A test asserts that.

★★ Who is shown goes both ways: `CompareSet::shownChanged` → `CompareChartFeed` →
`Chart::visibilityChanged` → `CompareChartFeed` → `CompareSet::set_shown`. It ends there, for two
reasons. The feed gives the chart all of the set's flags at once, and does not listen to the chart
while it does. And neither side emits for a flag that it had already (`docs/chart-design.md` §6.3).

**A click, end to end:**
1. The map's `TapHandler` (`MapPointerArea.qml`) calls `mapPointer.tapAt(point)`.
2. `MapPointer` places the point on the Mercator plane with `MapCamera`'s current view
   (`view::mercator_at`) and calls `view::pick` over the installed layers' payloads and the
   shown types (§5.3). Pick returns the `StationRef` (the payload holds it), which
   `MapPointer` passes to `selection.select(ref)`.
3. `Selection::changed` reaches four consumers:
   - `MapMarks` makes the station's ring source and label (§5.5);
   - `Query` rebuilds its menus from the station's capabilities and picks the defaults;
   - `Recents` records the station;
   - `SelectionFetch` coalesces the change with any query change made in the same turn and
     starts one fetch.
4. The fetch's GUI stage (§4.3) emits `outcome(Fetched{raw})`.
5. `Details` derives the display on the pool and installs the result in a GUI continuation
   (§4.4).
6. The panel's bindings update.

**One search, end to end** (§4.8):
1. Ctrl K (Shell's command) focuses `TopRow`'s search field; `Shell` shows `SearchPanel`
   under it while the field has the focus. The field keeps the focus throughout: its keys
   drive the panel (`TopRow.searchPanel`).
2. Each change of the text sets `StationSearch.text`, which ranks the favorites and the
   installed layers' indexes (`view::search`) and replaces the rows of its
   `StationListModel`: the matching favorites, then the other matches; the field then
   moves the current row to the top hit.
3. ↑ ↓ move the current row; Enter (or a click) calls `StationSearch::choose(row)`, which
   calls `selection.select(ref, Reveal::fly_to)`. `Shell` clears the field and gives the
   map the focus, which hides the panel.
4. `Selection` emits `changed` (a new station: the click's consumers, step 3 above) and
   `revealRequested`: `MapMarks` flies to the station, or waits for its provider's first
   layer (§5.5), and `Recents` puts it first.
5. The recents list changes in the settings, so `StationSearch` makes its saved rows again.

### 4.2 Strong types at the boundary

- **`view::StationRef`** is a `std::variant` with these alternatives:
  - `CatalogRef<Coops>`, `CatalogRef<Usgs>` and `CatalogRef<Ndbc>`, each `{StationId<P> id}`;
  - `ProjectStationRef{LayerId layer; std::uint32_t station}`.

  `LayerId` is a strong integer that a `ProjectLayerListModel` hands out. A `StationRef` never
  holds an index into a catalog that a refresh may replace.
- **QML holds no handles.** Picks happen in C++ from pointer positions (§5.3). Search,
  favorite and recent rows are selected by row index, which the model validates against its
  current contents. No id text travels from QML into C++.
- **Time.** C++ uses `core::Time` and `core::TimeRange::make`. QML sees milliseconds since
  the epoch only in the date pickers, converted at the view-model. The display zone is a
  `QTimeZone`, for display only.
- **Units.** Values stay `core::Length`, `Speed` and the like until `app` formats them for
  display.
- **Requests.** `core::make_request(…, query, now)` has one overload per provider (core
  design §2.16): CO-OPS takes the station's capabilities, USGS a `core::usgs::SiteSeries`
  (the site's metadata series, built explicitly from the series fetch's set, so the catalog's
  D33 subset does not compile there), NDBC nothing more. Each returns its request or a
  narrow error, which `core::to_query_problem` widens to a `QueryProblem`
  (`RangeOutOfBounds`, `core::coops::NotOffered`, `core::usgs::NotOffered`). A
  `QueryProblem` is shown in Details and never sent. A query is state, not a
  request: whether to fetch again is decided by comparing the requests, not the queries.
  A Latest range resolves at `now` floored to the minute, so requests compare equal only
  when made at the same `now`: `SelectionFetch` keeps the `now` of the request it sent
  (`SentRequest`) and makes `view::edited_request` at it again to compare.

### 4.3 The selection fetch

Two objects share the work:
- **`app::StationFetch`** (`mov/app/station_fetch.hpp`) fetches one station's data: one request at a
  time, given to it whole. It knows no `Selection` and no `Query`, so the compare set holds one for
  each member (`docs/chart-design.md` §6.3).
- **`app::SelectionFetch`** (`mov/app/selection_fetch.hpp`) drives one for the current selection:
  it turns changes of `Selection` and `Query` into requests. `AppState::selection_fetch()` is C++
  only, not registered for QML. Its signals, `generation()`, `loading()` and `stale_dropped()` are
  its `StationFetch`'s.

**`SelectionFetch`:**
- **One fetch per turn.** `Selection::changed` stops the fetch in its own turn, so a result for the
  previous station cannot land in between. `Query::requestEdited` stops it only when
  `view::edited_request` at the sent request's `now` differs from the request sent (`sent()`,
  §4.2). Either schedules one restart, on a zero-delay timer from the `TimerSource`, so a selection
  that also changes the query costs one fetch. `Query::fetchAsked` restarts as §4.7 says.
- **`cancel()`** (the panel's button) stops the fetch in flight, or the restart due this turn, with
  the outcome `Cancelled`. It does nothing when neither is there. What `Details` shows then is in
  §4.7.
- **`ask_network()`** (a Retry, a Refresh) restarts now, with the current selection and query, and
  always sends: neither the session nor the providers' cache answers.
- **The open session's answers** (`app::SavedAnswers`, `docs/phase6-design.md` §5). A restart asks
  the table for the query's `view::Question` first. With an answer it sends nothing and ends
  `Restored{answer}`, which has no `started`; a USGS site's saved series go to `Query::adopt` on the
  way.
  - While an answer is shown, an edit restarts only if it makes another question. So neither a
    catalog that lands nor the time sends a request.
  - `ask_network()` does so, and so does "Fetch" for a range that was not over when the answer was
    fetched; that holds until the question is another. `cancel()` gives the answer, and so does a
    fetch in vain of what was not shown yet. A `Fetched` outcome ends it, so older data never take
    the place of newer ones.
- **`asks_again()`** says whether a fetch asks the question that the data which came last answer.
  `Details` keeps those on the screen meanwhile (§4.7).

**`StationFetch`:**
- **Requests.** `start(EditedRequest, now, CacheUse)` stops the fetch in flight and makes the request.
  `sent()` is the request last made and its `now`. `stop()` ends the fetch without an outcome.
- **Providers.** `FetchProviders` is `providers::DataProviderRefs`, a reference per
  `DataProviders` entry. A request goes to the provider whose `Request` is its alternative
  (`providers::provider_for`); `core::ProviderRequest` is checked to have one alternative per
  provider, in the list's order (decision 105).
- **Outcome.** `FetchOutcome` is `Idle` (nothing selected), `InMemory{station}` (a project station,
  which is not fetched), `Unlisted{view::CoopsUnlisted}`, `NotOffered{QueryProblem}`, `Fetched`,
  `Failed{fetch::Failure}`, `Stalled` or `Cancelled`. `Fetched` holds the `RawSeries` (a variant of
  `fetch::Fetched<P::Value>` for each `P` of `providers::DataProviders`, the trail included) as a
  non-null `shared_ptr<const RawSeries>`: `raw()` reads it, `shared()` hands it to the pool.
- **Signals.** `started(gen)` (loading, progress unknown), `progressed(gen, FetchProgress)`, then
  one `outcome(gen, FetchOutcome)`. All three carry the generation of the fetch they belong to.
  - Each stop increases `generation()`, so after `Cancelled` or `Stalled` it is higher than the
    outcome's.
  - `Idle`, `InMemory`, `Unlisted` and `NotOffered` have no `started`, and neither has a
    `Cancelled` for a restart that was due but had not begun.
  - A fetch stopped by a later `start()` or by `stop()` emits no outcome.
  - Signals are synchronous. When a slot starts another fetch from inside an emission, the new
    generation's signals reach the later slots first. So where several listen, each drops a signal
    older than the last one it saw.
  - A generation belongs to one object: two fetches count from the same start.
- **One chain.** The fetch in flight is one `KeptChain` (§3.4 rule 2), `pending_`: one cancel stops
  whichever stage runs. A stage that `keep()` runs at once may have started the next one, so
  `keep_stage` stores a chain only if no later stage has begun meanwhile.
- **USGS is two stages.** `view::edited_request` gives `SeriesFirst{id}` for a site whose series are
  not adopted yet. The first stage fetches them. It hands the id, the `SiteSeries` and the clock's
  `now` of that moment to the `AdoptSeries` sink, `(id, SiteSeries, now) -> EditedRequest`.
  - `SelectionFetch`'s sink calls `Query::adopt`, which chooses the series: the user's on a second
    adoption (Retry, refresh) when the site still has it, else `core::usgs::default_series`
    (`core`'s default order, at the sublocation `usgs::map_default` picks). It then makes the
    query's request again.
  - A `QueryProblem` (no series to ask: `usgs::NotOffered::parameter`) ends in `NotOffered`; a
    `ProviderRequest` is the second stage, and becomes the request sent.
  - A sink that stops or restarts the fetch ends that stage.
  - `unwrap()` is not used: it cancels the nested future only when the outer one was already
    cancelled (`qfuture_impl.h:871-875`).
- **Stall timeout** (S8). One rule covers every fetch: the selected station's, a compared one's and a
  catalog refresh. It is `app::StallClock`, 120 s, which `StationFetch` and `CatalogRefresher` each
  hold.
  - The clock starts again at each sign of life (`fetch::Progress::signs`, PD §6.4): the fetch's own
    progress, any byte of its answers included. While the fetch waits at the origin gate, the host's
    answers to anyone count too: an answer, or each full 64 KiB of one. The clock also starts again
    when a USGS fetch goes to its second stage.
  - Being let through the gate is no sign, nor is a timeout. So everyone who waits for a silent host
    hears of it after 120 s, while six buoys at 25 s a file can wait their turns.
  - The clock stands still only in a pause that the server asked for (Retry-After;
    `Activity::held`), and starts again when that is over. No fetch waits out a pause longer than
    `RetryPolicy::max_retry_after` (120 s too, but a limit of its own). Each fetch that needs the
    host fails `RateLimited` at once, until no more than that limit is left. A fetch that is waiting
    out a shorter pause of its own fails when that is over. The message says when to try again: in
    so many minutes, or in an hour, the longest a host is held (PD §5.3).

  When the clock runs out the fetch is stopped and ends `Stalled`. The timer comes from
  `TimerSource` (§4.11), so tests drive it. The `Network`'s own limits still apply per exchange (30
  s without a byte, the throughput floor, PD §5.3). No deadline is set in `FetchOptions` (§12).
- **Progress** (D82): `done of total` from the head's read-only `ProgressView` (PD §6.4),
  through `keep(head, context, f, on_progress)`. The chain owns the `ProgressWatch`.
  - The stage drops the watch. If the latest progress was not heard yet, it hands that on in one
    synchronous call, with the stage's rules. Then it calls `f`. `cancel()` drops the watch too. So
    the last change is always heard before the result, and none after the result or the cancel,
    whatever order Qt dispatches queued calls in. A cancel made in that last call stops `f`.
  - With a plain `head.progress().watch()` neither holds, because a job can finish in the same turn
    that reports its last change. That is always so when the last unit ends a fetch that fails, and
    also when the merge finishes before the continuation is attached. The last `{n, n}` then arrives
    after the stage (PD §6.4).
  - `progressed` carries `FetchProgress{step, units, wait}`, and comes only when that changed.
    `step` is a `FetchStep{number, count}`: a USGS site whose series are not adopted yet takes two
    steps, any other fetch one. Within a step the units done and known never decrease.
  - `wait` says "Waiting for other requests", or that the service asked for a pause, once the fetch
    has waited for a second (`wait_told_after`, PROVISIONAL). So the spacing between a fetch's own
    requests never shows.
- **Stale drops.** A cancelled chain never runs its stage, but a head that has already finished at
  `keep()` runs its stage inside `keep()`, before `pending_` holds the chain. A job that ends in its
  first steps does that: an NDBC range wholly after now plans no units. A `progressed` slot that
  stops the fetch at that point reaches no chain. The generation check then drops the stage's result
  as stale; without it an outcome would follow the stop. `stale_dropped()` counts the drops and
  `staleDropped` signals each, so tests assert the drop rather than the absence of a change.
  Elsewhere the count stays 0.
- **It is never destroyed from inside its own signals or its sink**: the stage goes on using the
  object after it emits. An owner that drops one from there stops it and calls `deleteLater()`. The
  destructor checks the rule (`qFatal`), and `notifying()` says whether the fetch is inside such a
  call. A fetch waiting for its deferred delete still holds its sink, and the sink captures the
  owner. So the fetch is a `QObject` child of that owner, or is never started again.
- **Tests.** `test_station_fetch.cpp` drops a fetch from `started`, `progressed`, the outcome, the
  stall's outcome and the sink. The `[stress]` cases (`mov_app_station_fetch_stress`) add, restart,
  cancel and drop up to six fetches at random, some from their own signals and sink, at the gate's
  pace too. They check one outcome per generation, and that every fetch ends by itself before the
  final restart. They do not reach QTBUG-151272's path (a stage attached to a finished head, then
  cancelled), which rule 2 excludes. `test_selection_fetch.cpp` has the selection's side, and
  `mov_app_selection_fetch_stress`.

### 4.4 Display derivation

`Details` derives what the panel shows from a `Fetched` outcome, or from a project layer's table:
series in display units, labels, the tiles, the residual of an observed and predicted pair, and the
chart's content (`docs/chart-design.md` §6.2). §4.7 has the rules of a display. Its inputs are
`DisplayInputs`: the units and the zone, which `DisplaySetting` holds, and the NDBC column; of a
project layer also its `SeriesSettings` (what the user states of its series, and their shift). The
`Query` holds the choice of column with the station; `view::shown_column(choice, has)` gives the
column shown.

- It runs on the pool, with the inputs read when it starts. A generation (`display_generation_`)
  drops a result that something newer has overtaken; the task is never cancelled, and its future
  never stored in a chain.
- `DisplaySetting::changed`, `Query::displayChanged` and, for a station of that layer,
  `ProjectLayerListModel::settingsChanged` run it again on the raw series held. Nothing is fetched.
- Statistics are computed from the converted series.

`Details::state()` returns `const DetailsState&`, the variant that tests assert on (§4.7). QML sees
a projection of it. The messages of `Failed`, `Stalled`, `NotOffered` and `Unlisted` are plain
sentences naming the provider, with a next step where one helps ("Couldn't reach NOAA CO-OPS." /
"Check your internet connection."), from `mov/app/details_words.hpp`; the technical account
(`fetch::describe`: the window, the host, the reason) is `messageDetails`, which the panel keeps
behind a "Details" button, collapsed for each new message.

### 4.5 Startup, catalogs and refresh

No network request is made before the window is shown (P14):

1. **`main()`:** graphics API, `QGuiApplication`, metadata, projection data, fonts, settings
   read, composition, QML load. The only I/O is the settings file.
2. **`CatalogStartup::start()`, after the first frame** (`frameSwapped`; a window that never
   renders never loads). Phase *load*:
   - Runs `CatalogStore::load<P>()` for the three providers. Each catalog's layer is built
     on the pool (`app::build_layer_on_pool`, `view::build_station_payload`, §5.2), as a
     refresh's is, and installed on the GUI thread as soon as it is ready.
   - Starts the USGS key step (`app::UsgsKeyStep`). The composition makes it with
     `app::stored_usgs_key`: `load_usgs_key` (§4.12) on the `SecretStore`, bounded by 5 s
     (`startup_usgs_key_bound`), its `ended` the step's end. The composition root holds the
     `UsgsKeyLoad` for the session (its `answer` and `control` are the Settings page's). A
     key the read finds goes to `app::usgs_key_sink`, which calls `Network::set_usgs_key`
     and logs it, whenever the key comes: before the gate, or after it, from a keychain that
     answers late (decision 95). The startup never holds the key. A step that finishes
     cancelled or with an exception has ended with no key; the startup watches it with a
     `QFutureWatcher` (§3.4 rule 3). `mov/app/usgs_key.hpp` describes the whole path.
   - Reports what the load left behind. `Loaded::cache_error`, when the cache could not be
     read and the snapshot is used, is logged and shown under Settings › Data sources. The
     load's warnings are logged and counted there. Neither raises a toast.
3. **Phase *gate*, then *go online*:** once the three loads and the key step have ended
   (a count in `CatalogStartup`; nothing is sent before), then. The count, not `whenAll`
   over the three `then(this, …)` futures: §3.4 rule 3 forbids that, and with the count each
   install happens as soon as its own layer is ready. The key reached `set_usgs_key` already
   if one was found in time; one found later goes there when it comes, for the requests
   that follow.
   - for each catalog that `io::is_stale` (30 days), one background `refresh<P>`. The
     CO-OPS one carries the datum tables forward (decision 89,
     `docs/providers-design.md` §6.7): about 330 to 370 requests, a little over a minute
     at the host's spacing, where `stations build`'s full sweep takes about 1,400 and
     nearly five minutes. A failed `datums.json` keeps the station's table; only a lost
     station list leaves the catalog as it was (`Incomplete`);
   - `ready()`; then `ReleaseCheck::start()` if enabled and the last check is over 24 h old
     (§4.11).

Refresh rules:
- **Background refreshes are silent.** Their outcome (accepted with counts, or kept with the
  `RefreshProblem`) appears under Settings › Data sources. A refresh the user requests there
  shows "Refreshing… 3 of 9 requests" with Cancel, and ends in a toast.
- **An accepted refresh** rebuilds the provider's payload on the pool and replaces the source
  (one parse frame, §2.2). The selection keeps its `StationRef` and its Details. It loses its
  ring only if the station left the catalog.

GP changes `CatalogStore::refresh` in two ways so that these rules can hold:
- It takes `shared_ptr<const io::Catalog<P>>`. The GUI thread no longer copies a catalog by
  value.
- It returns `CatalogRefresh{RefreshStop stop; ProgressView progress; QFuture<Refreshed<P>>
  settled}`. Cancel calls `stop.cancel()`, which reaches the build (a Network-thread head)
  only, never the settle stage that runs on the pool. `RefreshStop` is move-only and has only
  `cancel()`. `progress` (G5) is the build head's read-only view (PD §6.4), taken before the
  settle; the "3 of 9 requests" line watches it on the Network's thread. `then` does not
  forward a future's progress, so `settled` carries none. The settle reports nothing, so the
  last `{n, n}` can arrive before `settled` finishes. A change queued before
  `stop.cancel()` can still arrive after it: the Settings flow drops its watch when it
  cancels, or ignores progress once it has left its refreshing state (`settled` is not a
  head, so `keep`'s progress overload does not apply). A stall rule for the refresh and the
  policy for a refresh requested while one runs are G6's (below).
- `Refreshed<P>{expected<Accepted<P>, RefreshProblem> outcome; fetch::Trail trail}`, with
  `Accepted<P>{shared_ptr<const Catalog<P>> catalog; optional<io::Error> write_error}` made
  on the pool. A cancelled refresh has no outcome: `settled` finishes cancelled.
  `CatalogRefresher` watches the value or the cancel with a `QFutureWatcher` it owns, one per
  provider, reused with `setFuture` (§3.4 rule 3).

`app::CatalogRefresher` runs the refreshes (G6). One per provider at a time:
- **Stall.** A refresh whose build has no sign of life for 120 s (`refresh_stall_timeout`) is
  stopped as stalled, by the same clock as a station's fetch (§4.3): a large page on a slow link is
  not a stall, nor is a turn behind stations that are being loaded from the same host.
- **No progress.** A refresh ends as stalled too when none of its requests is done for 15 minutes
  (`refresh_progress_timeout`), whatever it waits for. The stall clock stands still in a pause the server
  asked for, and starts again after it, so a server that always asks for one more would keep a refresh, and
  with it every later one of the network, for the whole session. A long list does not run into it: each
  request done starts the 15 minutes again.
- **A request during a refresh** of the same provider joins it: that refresh now ends in a
  toast. During a stop it is refused. `refresh<P>()` returns `RefreshStart{started, joined,
  stopping, no_catalog}`; a requested call's result is kept in `state<P>().last_request` for
  Settings, and a refusal is logged.
- **Cancel** stops every refresh under way. One whose build has finished cannot stop: its
  outcome arrives and is installed (accepted, with its toast if requested); a request in
  between is refused as `stopping`.
- **Silent means silent.** `refreshing`, `stopping` and `progressDone`/`progressTotal` count
  requested refreshes only; a background refresh shows only in `state<P>()` and the log.
- **The layer** of an accepted catalog is built on the pool (`app::build_layer_on_pool`); the
  refresh stays under way until it is installed.
- **Toasts** (requested refreshes only, one per provider): success; a warning when the
  catalog is kept, stalled, or accepted but not saved; an error when its layer could not be
  built (the cache already holds it); none after a cancel.

G6 measures frame hitches during a background USGS refresh: `QnamTransport` reads replies on
the GUI thread. **Method:** `tests/ui/bench_catalog_refresh.cpp` (hidden, `[catalog-refresh]`)
animates a window continuously and runs a real `CatalogRefresher` refresh of USGS through
`QnamTransport`. It replaces the snapshot's layer (16,902 sites). The reply comes from
`tools/bench/catalog_refresh/serve_usgs_catalog.py`, run in another process: one
`combined-metadata` page rebuilt from the snapshot (27,925 rows, 21.2 MB, 1.54 MB gzipped).
`tools/bench/catalog_refresh/run.sh <mov_ui_tests> 3` runs it three ways, three times each:
- plain: identity, all at once;
- gzip: gzip, all at once;
- paced: gzip at 2 MB/s.

The benchmark reports, per phase:
- **frame interval:** the time between `afterAnimating` signals on the GUI thread;
- **loop stall:** the longest gap of a 2 ms GUI-thread heartbeat;
- **longest dispatch:** the longest single event dispatch on the GUI thread, timed in an
  override of `QCoreApplication::notify` in the test binary (`tests/ui/timed_application.hpp`),
  with its receiver's class and event type;
- **render loop:** the thread `frameSwapped` came from.

Host: dev container, Release build (`release` preset with `MOV_ENABLE_QT=ON`), Xvfb 24-bit
with Mesa llvmpipe (OpenGL), Xeon E5-2696 v4, 20 threads, 2026-12-17. In every run
`frameSwapped` came from a render thread: Qt chose the threaded render loop. Each cell is the
range over three runs (each run's line: `tools/bench/catalog_refresh/run.sh`).

| Phase | Frame interval max (ms) | Loop stall max (ms) | Longest dispatch (ms) and what |
|---|---|---|---|
| Idle (2.9 s) | 16.5–17.3 | 2.5–3.3 | 0.2–0.3, `QQuickWindowQmlImpl` Timer |
| Refresh, plain (≈ 0.65 s to install) | 20.7–34.1 | 13.5–21.8 | 10.8–12.9, `QNetworkReplyHttpImpl` MetaCall |
| Refresh, gzip (≈ 0.74 s) | 16.7–16.8 | 87.5–89.2 | 34.4–77.6, `QNetworkReplyHttpImpl` MetaCall |
| Refresh, paced (≈ 1.4 s) | 20.6–24.4 | 9.5–10.5 | 9.2–9.8, `QNetworkReplyHttpImpl` MetaCall |
| Install, ±250 ms | ≤ 17.3 | ≤ 2.9 | (in the refresh's record) |
| For contrast: the USGS layer built on the GUI thread | 21.4–28.4 | 13.7–14.8 | 12.2–14.0, the build's timer |

The frame interval p95 is ≤ 17.1 ms in every phase. What is measured: in every refresh the
longest GUI-thread dispatch is `QNetworkReplyHttpImpl`'s queued call, where `QnamTransport`
reads the reply and Qt inflates a gzip body. With the whole gzip reply at once that one
dispatch takes 34–78 ms and the loop stalls for about 88 ms; plain, about 12 ms; at 2 MB/s,
under 10 ms. The install and the pool stages (parse, merge, settle, layer build) show no
dispatch near those. Under the threaded render loop the frame intervals did not show the gzip
stall in this round (round 0 saw one 77.5 ms frame in three runs), so the stall and dispatch
columns are the ones that say how long input and timers wait. Built on the GUI thread, the
layer would cost one 12–14 ms dispatch. These numbers cover neither MapLibre's parse of the
new source nor a GPU; G7a measured the parse (§5.2: a 38–101 ms sync for USGS on llvmpipe), GH2
measures on a GPU. Moving the inflate off the GUI thread is a follow-up (§10).

### 4.6 Errors, messages, toasts

Errors stay values up to `app`. `app::to_message` (`mov/app/to_message.hpp`) builds
`Message{title, body, details}` (`mov/app/message.hpp`) from `fetch::describe` (PD §6.9),
`io::Error`, a netCDF queue's `ReadError`, `RefreshProblem`, `QueryProblem` and the settings
file's errors. An export's words are `mov/app/export_words.hpp`'s. For a span of rejected
settings it returns `optional<Message>`: none when the span is empty. QML shows messages as plain
text only.

`NotificationListModel` holds toasts, shown bottom center. Its rows are the visible toasts
(roles `kind`, `title`, `body`, `details`, `actions`, `progress`); QML calls `dismiss(row)` and
`act(row, action)`, which check the indices.
- **Work under way:** `Toast::work`, a `ToastWork{optional<ToastProgress>}`, marks a toast that
  tells of something still running: it stays until its source ends it. `ToastProgress{done,
  total}` is there only when the extent is known; an export's is not, so its toast has no bar.
- **Kinds:** info, success, warning, error.
- **Lifetime:** errors stay until dismissed; the others leave after 6 s (from `TimerSource`).
- **Limit:** at most three are visible; a fourth waits.
- **Coalescing:** a toast with the kind, title and body of one still waiting replaces it in
  place, so a repeated failure queues one toast, not a row of the same one. The newer
  toast's origin answers its actions. Visible toasts are left alone.
- **Announcement:** each new toast is announced (`Accessible.announce`), and again when its kind
  or title changes ("Exporting…" that became "The export failed"). A new body or a step of the
  progress is not.

A toast names where it comes from once: `Toast{kind, message, optional<ToastOrigin>}`, with
`ToastOrigin{QPointer<ToastSource> source, RequestGeneration generation,
vector<ToastAction{label, ActionId}> actions}`. `RequestGeneration` is a strong type: the
source counts its requests. `ToastSource` is a small `QObject` interface: `act(ActionId,
RequestGeneration)`, which the model calls after closing the toast, and
`withdraw(RequestGeneration)`, which signals `withdrawn(source, generation)` to the model (the
signal carries the source; the model does not use `sender()`).
- The source checks the generation before acting.
- When the request is superseded, the source withdraws its toasts, shown or waiting. A toast
  with an origin and no actions can be withdrawn too.
- If the source is gone, the action does nothing and the toast is removed.
- A toast without an origin (the settings toasts) has no actions and is never withdrawn.

A selection fetch never raises a toast (S9). Its only Retry is the panel's. Toasts cover the
user-requested catalog refresh, Add data results, an export (its progress after 1 s, its cancel and
its end; `docs/chart-design.md` §6.4), an available update, a failed settings write and a startup
settings problem.

### 4.7 Query and Details

**`Query`** holds `view::RequestState`: the time range and the station's choice (product or
parameter, datum), which the Details bar's fields edit. **`DisplaySetting`** holds how the
answer is shown: the units and the display zone, the user's one setting (decisions 118 to
120; "As built (G18)" below). They offer:
- **Time-range presets:** last 24 hours, 3 days, 5 days and 30 days (`view` presets; a
  preset ends now, floored to the minute) and Custom (start and end in the display zone).
- **Product menu** from the station's capabilities:
  - CO-OPS: `view` menu rows filtered by `core::offered`;
  - USGS: the site's `SeriesSet`, adopted (`Query::adopt`) from the series fetch;
  - NDBC: the standard-met columns.
- **Vertical datum** (CO-OPS only): the station's offered datums (D32).
- **Units:** Metric or English.
- **Display time zone:** the setting's; Settings lists every zone (§4.10), the quick menu
  the system's, UTC and the named one set last.

Range, product and datum emit `Query::requestEdited`; a datum chosen while the product takes
none emits only the choice's NOTIFY. The NDBC column emits `Query::displayChanged`, units and
zone `DisplaySetting::changed`: Details shows what it holds again.

**Defaults for a newly selected station** (`core` default orders; `coops::default_query`
and `usgs::default_query` build the whole query, `nullopt` for a station with nothing to
offer):
- **CO-OPS gauge:** observed against predicted at 6-minute interval, at MSL if offered
  (decision 151), else the first offered datum (a gauge serves STND, listed or not).
- **CO-OPS met or air-gap station:** its first met product (wind, pressure, the
  temperatures, then the rest), else air gap, even when it also has harmonic predictions.
- **CO-OPS prediction-only station:** predictions at 6-minute interval with the same datum
  rule.
- **USGS:** 62620, 62619 or 00065 before 00060.
- **NDBC:** `WSPD`, then `WVHT`, `PRES`, `ATMP`, `WTMP`.

**The Range field** is `app::RangeField`: the presets, the custom range, the days offered and
their reasons. The `Query` is one, for the selected station, and `ComparePanel::range` another, for
the compared ones, so `RangeButton.qml` and `RangePopover.qml` serve both bars.

**As built (G10a).** The rules are `view`'s (`mov/view/query_state.hpp`); `app::Query` holds
one `view::RequestState` and maps each edit's `view::EditEffect` to its signal.
- **State.** `RequestState{range, station}`; the `DisplayChoice{units, zone}` is
  `DisplaySetting`'s. `view::edited_request` takes only the `RequestState`, so no display
  edit can change a request. `station` is a `StationChoice` variant: `NoStation`,
  `ProjectStation`, `CoopsUnlisted{station, reason}` (`no_catalog`, `not_in_catalog` or
  `offers_nothing`, for the Parameter field's words), `CoopsChoice`, `UsgsChoice` or
  `NdbcChoice`. A `CoopsChoice` holds the station's menus and one chosen row of each, so
  every product and datum it holds is one the station offers. Its only constructors are
  `start` (the defaults), `wished` (a session's choice) and `relisted` (a refreshed catalog). A
  station without its menus keeps the choice it had, or was opened with, as a wish
  (`CoopsUnlisted::wish`, `UsgsChoice::wish`), and gets it when the menus come. If the catalog
  offers it no more, the default takes its place and `goneNote` says what is gone, until the user
  chooses. `NdbcChoice::column` is a row
  of `ndbc_column_menu` (`view::NdbcColumn`): a display choice kept in the station's choice
  because it starts anew with each station. The range carries over to the next station. A session
  starts at the 3-day preset (decision 150); v4 started at the last day. The CO-OPS datum the user
  picked last (`Query::picked_datum`) carries over too, also to a station that joins the
  comparison. A station that does not serve it starts at its default, and the pick is kept for the
  next one (decision 153). A session's datum is the choice of its station and not a pick: it
  carries over to no other one.
- **Menus.** Computed from the state when read (`view::product_menu`, `datum_menu`: rows
  of a label and a detail, and the chosen row). The datum menu lists the `coops_datum_menu`
  rows the station serves: the tidal datums high to low, then NAVD88, STND and IGLD85. The
  USGS series menu lists the site's continuous logical series, the map's parameters first,
  each labeled with USGS's parameter name and, as its detail, the sublocation and web
  description (D37). The NDBC menu is `ndbc_column_menu`, `default_column_order` first.
  Nothing is chosen there until the user picks a column; Details shows
  `view::shown_column(choice, has)`: the user's column, else `default_column` of the result.
  QML picks every row by index. The range menu is the four presets, which `chooseRange`
  takes, then Custom, which only `setCustomRange` makes. `rangeStartMs` and `rangeEndMs` are
  undefined only at a clock no range fits. `setCustomRange` returns a `Query::RangeOutcome`
  (`Accepted`, `OutOfBounds`, `EmptyOrInverted`, `BeforeHistory`, `AfterToday`,
  `AfterPredictions`), from
  `view::custom_range`.
- **Signals.** The NDBC column emits `displayChanged`, not `requestEdited`: every column
  comes in one request. A CO-OPS datum chosen while the product takes none
  (`view::EditEffect::choice_changed`) emits only `choiceChanged`. `requestEdited` also
  fires when an installed CO-OPS catalog changes the selected station's choice, for
  example a favorite selected before the catalog loaded. `adopt` emits neither signal,
  only the menus' QML NOTIFYs.
- **Request.** `view::edited_request(request, now)` gives `NothingToFetch`, `CoopsUnlisted`,
  `SeriesFirst` (a USGS site whose series are not adopted yet), a `ProviderRequest`, or a
  `QueryProblem`. Once its series are adopted, a USGS site asks its chosen series
  directly. Requests compare equal only at the same `now` (§4.2).
- **Zones.** `DisplaySetting` takes an `app::ZoneSource` (in `AppStateServices`, as the clock is;
  `PlatformZones` in the application) for the `QTimeZone` of an id and the system zone's id
  for its label. The system zone is `QTimeZone::LocalTime`, so it follows the system during
  a session.
- **Units and zone: one setting (decision 120).** `app::DisplaySetting` is the one owner of
  their menus and edits, for Settings › Units & time (`chooseUnits`, `chooseZone`) and the
  quick menu (`chooseUnits`, `chooseQuickZone`); `Query`, `Details`, the scale bar and the
  search read it. It writes `preferences.display`, stored as `defaults/units` (`metric`, `english`) and
  `defaults/displayZone` (`System`, or a zone id: an IANA id or a Qt offset id such as
  `UTC-05:00`; the keys keep their names for the files already written). A change emits
  `changed` at once. The quick menu keeps the last named zone for the session, so the user
  can go to UTC and back. A stored id the platform does not know shows as the system zone
  everywhere, Settings included, is logged once, and stays in the file until another is
  picked.

**As built (G18): the Details bar (decisions 118, 119).** QML `QueryBar` (pinned in the
frame's `pinned` slot), `RangePopover`, `UnitsButton`; design `FieldButton`, `MenuField`,
`DateField`, `MonthCalendar`, `Popover` (§6.4).
- **Menus as models.** `productMenu` and `datumMenu` are `app::MenuListModel`s: a
  `view::Menu`'s rows (label, detail, group, dormant) with the chosen mark, the typed
  `filter` (every word, folded as search folds, in label, detail or group) and
  `showDormant`; the role `row` is a shown row's place in the whole menu, what
  `chooseProduct` and `chooseDatum` take. Rows equal to the shown ones move only the
  chosen mark, so an open list keeps its place; other rows start an open list over,
  unfiltered. `hiddenGroup` names the group behind the "Show N more: …" row. A dormant row
  that is the chosen one is always shown.
- **Groups.** `view` tables: `coops_product_menu` rows carry Water level, Meteorological or
  Oceanographic; `coops_datum_menu` Tidal or Geodetic and station; `ndbc_column_menu` Wind,
  Waves, Air, Water; USGS series take `usgs_group_of(parameter)` from
  `usgs_parameter_groups` (water level and flow, water quality, weather, else Other), then
  "No data in 30 days" for a series whose last value is older than
  `core::usgs_current_within` (from the series metadata, so it costs nothing). A USGS row's
  detail is "code · unit · sublocation · description". `view::groups_contiguous` holds
  every table to one run per group.
- **Fields.** At the card's width (520 px) none elides with its default choice: Parameter
  shows a glyph in place of its label, and the CO-OPS rows say "Water level" (observed
  against predicted, 6 min), "Water level, hourly", "Observed only, …", "Predicted only, …",
  the group naming what they measure. A disabled field keeps its tab stop and gives its reason in
  its tooltip and description.
  - Parameter: busy while a USGS site's series load (`seriesPending`). Without a menu it is
    disabled, with `parameterNote` as the reason (a CO-OPS station not in the list, a project
    station: "Every series of the file"), and reads as the title of the chart, or "None" before
    there is one. It is filterable past eight rows. An NDBC buoy with no
    column chosen reads "Automatic".
  - Datum: shown when the station has datums. While the product takes none it is disabled, with
    `datumNote` as the reason ("Wind takes no datum").
  - Range: `rangeText`, 212 px at most, with `rangeDescription` in its tooltip and accessible name.
    It is disabled for a project station, and reads the time that the station's data span, as a
    Custom range is written ("Sep 10 – 14, 2008"): what its chart spans
    (`RangeField::set_charted`), or "Times from file" while there is no chart.
- **Range popover.** The four presets with `presetSpans()` ("Dec 21, 21:12 – now"), applied
  on a click; From and To `DateField`s ("Dec 19, 2026 21:12" or ISO, a year of four digits,
  `view::parse_civil_time`); the `MonthCalendar` over day numbers in the display zone, for
  the field last pressed or focused (one day picked for both is 00:00 to 23:59); the zone;
  and "Fetch range".
  - **Instants are the truth.** The popover holds two instants; a field shows one, and only
    typing in it is parsed. So a range left alone is not changed by its text, and a zone
    change shows the same instants in the new zone. A typed time that comes twice (the hour
    repeated in autumn) is the first of the two, also when the field held the second: only
    the untouched field keeps that. A time the clocks skip is an error, in words.
  - **Limits.** `view::day_problem` refuses the days outside `view::day_limits`, in the
    display zone: before the provider's first (`view::history_table`: CO-OPS and USGS keep
    their whole record, NDBC begins in 1970), and after today unless the parameter includes
    predictions (`view::includes_predictions`, decision 121: the CO-OPS "Water level" and
    "Predicted only" rows; these stop two years after it, `view::prediction_reach`). The calendar
    draws those days off; a typed one gets the same reason under its field, and `setCustomRange`
    refuses it. A range carried over from another station or parameter is kept, with the reason
    under the bar (`rangeLimitNote`). Today and the limits are read each time the popover opens and on a
    zone change.
  - **Past now.** A "Water level" range past now shows the observations so far and the
    predictions to its end; one wholly after now the predictions alone. CO-OPS answers the
    observed half with "no data" (HTTP 200), which the pair takes as an absent half. "Peak
    predicted" is over the whole range, the residual only where both halves have a value.
  - **Hourly water levels** are published only once verified (provider-apis §2.2). The two
    product rows with hourly observations say so (`view::Published::once_verified` in
    `coops_product_menu`). With no data, "Observed only, hourly" shows that sentence as its empty
    state. "Water level, hourly" shows its predictions, with the sentence below them
    (`Details.observedNote`).
  - **"Fetch range" always asks** (`Query::fetchAsked`): on the range set already,
    `SelectionFetch` fetches again unless its data are here or on their way, so it is a way
    out of a failure or a cancel. A range that ended after the time it was fetched is
    fetched again too: there may be new observations. The cache keeps none of those
    (`fresh_data`).
- **Another station closes the bar's popups** (`Query::stationChanged`); a USGS site's series
  arriving do not.
- **Texts.** `rangeText` is a preset's name or a Custom range's days ("Nov 28 – Dec 4", "Dec 19 –
  25" within one month, "Dec 19"). An end at midnight names the day before. When either day is not
  in the current year, the year comes once, at the end ("Sep 12 – 18, 2004"); when the two years
  differ, both days have theirs. `rangeDescription` has a Custom range's times, years and zone. It
  has no bounds for a preset, since those move with the clock.
- **Units quick menu.** The units line is a `UnitsButton` ("m above MLLW · UTC"; the unit
  and datum never elide; the zone elides first, and reads as on the chart's time axis: "MDT" for
  data of a summer in winter too; screen readers hear the zone's full name) opening a `Menu`:
  Metric, English, the quick zones, and "All time zones…", which asks the Shell to open Settings
  at `units`.

**`Details`** shows:
- **Also here** (decision 161): under the header, the other
  stations at this place on the ground (`view::at_one_place`), hidden types too. One is a button
  that selects it; more are listed as on the map (`AlsoHere`, `AlsoHereRow.qml`).
- **Header:** provider and station type, name, id and position, a favorite star (an
  outline, filled for a favorite; §4.8; in Compare mode "Remove all" has its place,
  `docs/chart-design.md` §7.3), Refresh (D158, below), Export (the export dialog,
  `docs/chart-design.md` §7.4; enabled with a chart to export, or an export to cancel), Expand
  (the chart over the window, §7.2 there; enabled with a chart) and a close button.
- **Refresh** (D158): one icon button in the header, in both modes, between Compare and Export: with
  the buttons that act on what is shown. It fetches the same station, choice and datum over the same
  range; a preset such as "Last 3 days" ends at the new now, a fixed range stays. It always sends a
  request, through the providers' gates as any other: what the providers' cache holds is not read,
  only replaced (`providers::CacheUse::renew`), and stays when the fetch fails. The same goes for
  Retry.
  - *Off with a reason*, as a field of the bar is: drawn disabled, with its tab stop and the focus
    that pressed it, and the reason in its tooltip and description. "Data are on their way", "The
    data come from a file", "No data are shown". So a second click does nothing.
  - *It is the one way to ask again for what is shown.* The Retry that stood beside "Saved …" and
    "Show the saved data" are gone. The Retry of a message stays, in the middle of it. Refresh and
    its key do the same there, as they do in Compare mode when every station has failed.
  - *Its command* "Refresh" is in the menus, with the platform's key (F5; ⌘R on macOS).
- **Stat tiles:** for a gauge, peak observed, peak predicted and largest residual.
- **Footer:** count, interval and fetch age; during a refresh its progress and Cancel.
- **Chart:** the series over time (`docs/chart-design.md` §7.1).

Project stations select the same way. Their Details come from memory, with no fetch. A model run's
station is shown beside its gauge, which is fetched, and a gauge beside its runs
(`docs/phase6-design.md` §3.5); Refresh is then the gauge's.

**As built (G10c).** `mov/app/details.hpp`, `data_state.hpp`, `displayed.hpp`, `series_list_model.hpp`;
`mov/view/series_display.hpp`; QML `DetailsFrame`, `DetailsPanel`, `StatTile` and
`chart/ChartView`.
- **State.** `DetailsState` is `Empty`, `Loading{FetchProgress}`, `Ready{shown, arrival,
  inputs}`, or one of `SelectionFetch`'s outcomes as it is: `Unlisted`,
  `NotOffered`, `Failed` (the `fetch::Failure`, worded at the projection), `Stalled`,
  `Cancelled`. An `Arrival` is `FetchedArrival{raw, station, request, requested, fetched}` or, of a
  project station, `ProjectArrival{raw, station}`. `Loading`, `Arrival`, `Ready` and `severity_of`
  are in `mov/app/data_state.hpp`, since the compared stations have them too. `Ready` keeps the raw
  series to display again and the time it arrived (the footer's "Updated 2 min ago", re-worded
  every 30 s from the `TimerSource`). A selection
  change makes the state `Loading` at once, which also drops a display under way, so the
  previous station's data never shows under the new header. Cancel shows the last `Ready` again,
  with its chart as it was left (`docs/chart-design.md` §6.2), if that still answers the current
  query: `view::edited_request` must make the same request for both (the NDBC column is not part of
  a request). Otherwise the state is `Cancelled`, which offers Retry.
- **While what is shown is fetched again** (`SelectionFetch::asks_again`: Refresh, "Fetch range" on
  the range set already, a new catalog) the state stays `Ready` with the older data, and nothing of
  the chart changes: its window, its hidden series, the crosshair. `refreshing` is true, and
  `progressKnown` and the rest are the refresh's. The newer data take the place of the older when
  they are displayed. When none come, `notRefreshed` says why over the tiles, "Not refreshed:
  Couldn't reach NOAA CO-OPS", with the message's icon, and aloud; it stays until the next refresh or
  other data, and the footer has no green check meanwhile. Cancel ends it without a word, also while
  the newer data are being displayed. The progress bar is in the gap over the content (`DetailsFrame`),
  in no layout, and in sight wherever that is scrolled to. The footer's row has the progress in words in place of the summary, and
  Cancel in place of the fetch age. So the card keeps its height.
- **A session's data** (`Restored`, §4.3) are shown as a fetch's are. The footer says when they were
  fetched, "Saved Dec 20, 14:05". Refresh asks for newer ones.
- **Display.** `view::display_series` (Qt-free) converts each series to the unit system
  (one that does not convert stays in its own unit), adds the residual of an observed and
  predicted pair (hidden at first), and makes the tiles: peak observed, peak predicted and
  largest residual for a pair, else the first series' highest, lowest and mean (of a run's wind or
  current the computed speed's, which comes before its components), but none for a
  direction (`core::is_direction`: the mean of 350° and 10° is not south); plus the
  count and the median step. `app::derive_display` picks the series from the `RawSeries`
  (CO-OPS shapes, the USGS instantaneous series, the NDBC shown column) and words the tiles in
  the display zone. A tile's value has the digits that its series comes with
  (`ShownSeries::notation`, as in the chart's table), whatever the zoom, and a file's no more than its
  unit's display precision (`view::file_digits`); a pane's digits follow its ticks instead. The
  tile's time is short, "Dec 21, 20:54", but never ambiguous (`app::time_text`): it has the year
  when that is not the current one, and the zone's letters in the hour that clocks read twice.
  `derive_display` runs on the pool through `run_guarded`. A display whose inputs (`DisplayInputs`,
  §4.4) are no longer current when it finishes is made again. A change of the zone alone shares the
  series shown, or those of the display under way, and words the tiles again (`docs/chart-design.md`
  §5.1). Each series has a `view::SeriesColor`, an index into `Tokens.seriesColors`: observed,
  predicted and residual have their own, the other series (CO-OPS wind's three) take the rest in
  turn.
- **Projection.** `kind` (`Details.Ready`, …), `loadingTitle`, `progressKnown`,
  `progressFraction` (over the steps), `progressText`, the message's title, body and details,
  `canRetry`, `refreshing`, `refreshNote` (why `refresh()` does nothing now), `notRefreshed`, the
  header fields,
  `seriesTitle`, `unitLine`, `summary`, `fetchAge`, and the models `series`
  (`SeriesListModel`: label, unit, datum, `swatch` (the color index), `shown`,
  `predicted`;
  `setVisible(row, visible)`; a view of the chart, which owns the visibility), `stats`
  (`StatListModel`) and `chart` (`Chart`).
- **QML.** The frame's header is the station's. It has the star, bound to `Favorites`, and Export
  and Expand, which ask the Shell for the export dialog and the expanded chart. The content scrolls
  under the header when the Shell's cap is shorter than the panel. The panel shows one part per kind
  in one column rather than a `StackLayout`, so it is as tall as the part shown. The chart slot is a
  `Loader` of `ChartView`, made with the data and gone with them: loading, errors and "no data" are
  the panel's other parts, never the chart's. A chip's swatch (`SeriesSwatch`) has the pattern of the
  line: short dashes for a prediction, else the layer's own (`docs/chart-design.md` §5.2). The frame clips its scrolled content a little outside it, so no focus ring
  is cut off. The chart under the pointer and the keys: `docs/chart-design.md` §7.1, §7.5.

### 4.8 Search, favorites, recents

**Search** (Ctrl K) runs on the GUI thread: a keystroke is ranked and its rows made
synchronously (measured below, under 4 ms).
- **Index.** Each `ProviderLayer` carries an immutable `view::SearchIndex`, built on the pool
  with the payload (`search_index_of`). For each station it holds the ref, the id, the name
  and the location's unit vector. Ids and names are folded by `app::fold_for_search` (Qt):
  `QString::normalized(NFKD)`, marks removed, then `toCaseFolded`, as UTF-8. A USGS station
  also matches by its number without the agency (`01646500` for `USGS-01646500`), as an id.
- **Ranking** (`view::search`, Qt-free): exact id, then id prefix, then name word prefix,
  then name substring. A word starts the name or follows an ASCII byte that is neither a
  letter nor a digit. Ties go nearest the settled map center first, by the dot product of
  the stored unit vectors with the center's, so a query does no trigonometry. The top 50 by
  `std::partial_sort`.
- **Rows** (the owner's order). `StationSearch` holds the text, the provider filter and one
  `StationListModel` in three sections, each row with its `Section` (a `Q_ENUM`) and its
  section's title, so one `ListView` with sections serves the keys:
  - an empty field: every favorite in the user's order ("Favorites"), then the recents
    ("Recent");
  - text: the favorites that match it, all of them, ranked by the rules above
    ("Favorites"), then the best 50 other matches ("Stations"). A favorite is listed once:
    the results leave the favorites out (the search asks for 50 plus the matched
    favorites, so 50 remain). No recents. The provider chip limits both sections.
  A match's line reads "NOAA CO-OPS · 38 km S of map center" (`view::from_center`,
  `core::initial_bearing` on an eight-point rose); a row of the empty field has none. A
  station no installed catalog has reads "Not in the current station list", and does not
  match text (search knows only installed stations). The rows keep the map center of when
  they were made. The panel's heading counts the matches, favorites included.
- **What a keystroke remakes.** Each section is replaced in place (`dataChanged` over the
  common length, then inserts or removals at its end), so rows keep their delegates. The
  favorites match through their own `view::SearchIndex`, made with the saved rows; a row's
  star is looked up in a set of the favorites. The favorite and recent rows and that index
  are made again only when their inputs change: a layer install, the units, or either list.
- **Measured** (Release, GCC 14, Xeon E5-2696 v4 at 2.2 GHz, the dev container):
  `StationSearch::setText` with 40,000 keys, 500 favorites and 10 recents takes 2.6 ms for
  a one-letter query (which matches nearly every favorite: 500 favorite rows plus 50
  results), 1.1 ms for "gr", 0.56 ms for "grand river" and 0.58 ms for one that matches
  nothing, the rows included (`tests/app/bench_station_search.cpp`; QML's delegates not
  counted);
  `view::search` alone takes 2.2 ms for a one-letter query, 1.0 ms for "grand" and 0.8 ms
  for one that matches nothing (`tests/view/bench_view.cpp`). Both under 4 ms: no
  generation, no pending query.
- **Keys:** ↑ and ↓ move, Enter selects and flies to the station, Ctrl Enter toggles the
  favorite, Esc clears the text, then closes. A chip limits the matches to one provider.
  Moving the pointer over a row makes it current, except over its star. A row made under
  a still pointer (the panel shown, a keystroke) does not: the first hover the panel sees
  only records where the pointer is.
- **The row's star.** Every station row (result, favorite or recent) has a star button
  at the right, before the id: an outline when the station is not a favorite, filled in
  `Tokens.warning` when it is (`IconButton`'s `fillsWhenChecked`). A click toggles the
  favorite and nothing else: the row is not chosen, the field keeps the focus (the button
  takes none), so the panel stays open. The station moves in or out of Favorites at once;
  the keys' row follows its station, not its index (`toggleFavorite(row, current)` returns
  where the current row's station is afterwards: in its section, else another, else the
  row at its index). Ctrl Enter does the same for the keys' row. To screen readers it is a
  button named "Favorite <name>", pressed when the station is a favorite. A recent's row
  has a history mark at its left; the others the provider's dot.
- **QML.** `SearchPanel.qml`, a sibling in the Shell placed under the field (`TopRow.searchBox`)
  and over the cards below, shows while the field has the focus or its provider menu is
  open. The field keeps the focus and its keys drive the list (`TopRow.searchPanel`). Enter
  and a click choose, clear the field and give the map the focus.

**Favorites and recents** (D62, D84) are lists of `{provider token, id}` strings in the
settings file (`noaa_coops:8761724`): `state/favorites` and `state/recents`, one
comma-separated value each (`view::SavedStationList`; no id holds a comma). Recents are most
recent first, at most 10; favorites are capped at 500.
- **Writers.** `Favorites` (the Details header's star and each search row's, both outline
  or filled as above; search's Ctrl Enter) toggles a station; at the cap nothing is added
  and an info toast says why. `Recents` puts
  first each catalog station the selection moves to, and each one chosen from search,
  favorites or recents even when it is already selected (`Selection::revealRequested`). Both
  write `UserSettings` through the store.
- **On read**, an entry whose syntax does not parse is dropped, and one `SettingProblem` per
  key names all of them (`SettingsReader::read_each`; `read` does not take a lenient key, so
  the report cannot be lost). A repeat and entries past the cap are left out silently.
- **Resolution** happens when the rows are made, against the installed layers. An entry that
  names no station in them stays in the list, shown dimmed as "Not in the current station
  list".
- **Writes** always store the list as the user left it. Resolution never touches the stored
  lists.

### 4.9 Add data

Phase 4 accepts only the formats D74 lists. Phase 6 adds ADCIRC's outputs and files of high-water
marks, and with them the options pane (`docs/phase6-design.md` §2, and §2.7 as built).

**Entry points:** the Data panel button, the app menu, Ctrl ⇧ O, and a drop anywhere. Since
Phase 6 also a file named on the command line or opened from the system
(`ui::FilesToOpen`, `docs/phase6-design.md` §6.6).

**Drops:**
- One `DropArea` parented to `Overlay.overlay`, with a high `z` and
  `keys: ["text/uri-list"]`, routes every drop to `addData.addFiles(urls)` (§2.1: a modal
  popup would otherwise swallow it).
- With the Add data dialog open, the files join its list. Otherwise the add-data flow starts.
- Only local files are accepted (`QUrl::isLocalFile`). A drag carrying none is refused at
  drag-enter, so the cursor shows it.
- A folder is refused with a message (D83).

**Detection** runs `io::detect_file` on the netCDF queue at `High` priority. Each file has
its own status, progress (queued, running, done) and Cancel (`TaskStop::cancel()` on its
task: immediate for a task still queued, at the next stop poll for the running one).

| Detected kind | Phase 4 |
|---|---|
| `station_netcdf`, `foreign_cf_netcdf`, `legacy_station_netcdf`, `imeds` | Read: netCDF on the queue, IMEDS on the pool. Added as a project layer with a name, station count, time span, the next palette slot, a visible switch and a menu (§6.6); its stations on the map, in search and in Details. |
| `adcirc_netcdf`, `adcirc_ascii`, `hwm_csv` | Since Phase 6 read, with the options that the pane asks for. In Phase 4 listed as the next row's. |
| `dflow_netcdf`; `session` (since Phase 6) | Listed as "arrives in a later version" with the reason. |
| `unrecognized_text`, `unsupported_netcdf`, `other_format_netcdf`, a read error | Listed as "can't be read", with `describe`'s reason. |
| `legacy_session` (since Phase 6) | Listed as "can't be read", with what to do instead: its data files can be added themselves. |

D55 applies: when every file loads with nothing to ask and no warning, the files are added
silently and a success toast says so. Otherwise the dialog opens, showing the file list with
statuses.

**The dialog since Phase 6** (`AddDataDialog.qml`, the approved drawing of D143): the list at the
left, 52 px a row, and the pane of the selected file at the right.
- The list (`AddFileList.qml`) is one Tab stop, its selected row; Up, Down, Home and End select
  another. A row says its kind and status; Cancel is an icon in the row while the file is under way.
- The pane (`AddDataPane.qml`) has the file's name, then the fields of its form (`HwmFields.qml`,
  `RunFields.qml`), or how the file went, or, while it is under way, a bar. It scrolls where the window
  is low; the footer stays.
- **Add** takes the file in the pane, **Add all** every one whose options are complete, but for those
  with something in them that the user should see first (`docs/phase6-design.md` §2.7). Both buttons are
  always there, and off while there is nothing for them, so that none comes to be where another was
  pressed; a double click on Add adds one file. After Add the pane goes on to the next file that asks, and
  the focus stays on Add, or goes to Done when nothing is left. Nothing in the dialog moves by itself.
- The date of a run's start is a `CalendarField` (§6.4). `RunOptions` reads the day in it and writes the
  one chosen as "Sep 5, 2004", all in UTC. No day is off: a run may start before 1970 or after today.
- What is wrong with an answer stands under its field with a mark, not only in color; the field has it
  as its description, and it is announced when it comes.
- Closing drops the files that still need options, and a toast says how many were not added.

**As built (G13, P8).**
- `view::file_kind_table` (`mov/view/add_data.hpp`) is the table above: one row per
  `io::FileType` with its route (`view::AddRoute`: read at once, inspected first, asked about, or not
  read; `reader_of` in `src/app/add_data.cpp` says by what a kind is read that is read at once), its
  label and, for those not read, the reason shown. `view::needs_dialog` and
  `view::adds_silently` are D55's rule over the files' `AddStatus`.
- `app::AddData` follows each file through detection (`NetcdfQueue::detect`), for an output of
  ADCIRC the inspection, its read (on the queue, or on the pool with an atomic stop) and its
  build (`build_station_content` on the pool), with a stage counter so a cancelled stage's
  result is dropped. A `QFutureWatcher` per stage (`mov/app/task_watch.hpp`) reports its start
  (waiting → detecting or reading) and its end. `AddFileListModel` holds the rows; a row's bar shows only while its
  stage runs (`running`), not while it waits.
- **Order.** Each file reserves its layer's id when it comes. A built layer waits ("Waiting
  for the files before it") until every file before it has ended, so the layers' rows and
  palette slots follow the order the files came, whatever order their reads end in.
- **Reads of text are admitted** at most `AddData::text_read_limit()` at a time: half the
  global pool's threads, at least 2. The others wait ("Waiting"), so a large drop leaves
  threads for Details' display and the map's work; "Reading…" means the read was given to the pool. A
  cancelled read keeps its place until its task ends.
  Measured (`tests/app/bench_add_data.cpp`, hidden): Release build, dev container,
  Xeon E5-2696 v4, 20 pool threads, so 10 reads at once. A 49-file drop of 20 stations ×
  8,760 hourly values each was added in 254–292 ms (three runs); a project station's
  display, asked for while the drop was read, reached the GUI thread in 0.9–1.5 ms,
  against 0.9–1.1 ms idle.
- **A file that does not respond.** netCDF-C cannot be interrupted, so a stage on the
  netCDF queue has no hard timeout. One that has run 30 s (`AddData::not_responding`)
  shows "Not responding"; its Cancel ends the row at once and stops waiting for it, but its
  task runs on until netCDF returns. The files behind it on the queue say they wait for it.
  At quit the queue's join (§3.4) still waits for that task: a file that never returns
  holds the shutdown. The inspection of an ASCII file, on the pool, has the same watchdog, and so
  has the look for a run's stations, which says it in the pane.
- **Batches (D55, decision 110).** Files added while the dialog is closed form a batch. It
  ends with a success toast when none needs the dialog (cancelled files need none), or
  opens the dialog as soon as one does. A batch still under way after 1 s
  (`AddData::progress_delay`) shows a toast, "Reading N files…", with its progress and
  Cancel (the whole batch); that toast becomes the done toast in place
  (`NotificationListModel::update`), or is withdrawn when the dialog opens. The dialog
  tells AddData of its close as the close starts (`aboutToHide`: Done, Close, Escape), so a
  file that ends during the exit transition is the silent batch's; the files that ended
  go.
- **A session** (`.movs`) that is the only file added is opened in place of the one there
  (`AddData::sessionFound`, `SessionCommands::open`) and is in no list. With other files it is refused in its
  row (`NotAlone`).
- `app::ProjectLayerListModel` holds the layers. A `ProjectLayer` has an id, a name, the shown
  flag and its content: a `StationLayer` or a `HwmLayer` (P4 of `phase6-design.md`). A station
  layer is a `StationContent` (the table, the payload with its GeoJSON features, the search
  index, `view::ProjectSummary` and each column's extremes), shared read-only, and its
  `view::StationSettings`: the role, the color and the `SeriesSettings`. The map's one project
  source is the layers' features joined (`view::project_source`, `io::join_feature_lists`),
  once per event-loop turn however many layers came or went in it; the build made the features,
  so the join cannot fail. Only a layer whose stations nest (§5.2) has its features written anew.
  `mapLayers` gives QML each layer's property, color and shown flag, keyed by
  `view::project_map_layer`.
- `layersChanged` says that a layer came, went, was shown or hidden, or has another name or color;
  `settingsChanged(LayerId)` that its role or its `SeriesSettings` changed. A `StationLayer` is made
  and changed only with settings that fit its file. Details and
  `CompareData` display a station of it again on the second, as they do for new units: the
  `SeriesSettings` are part of a `ProjectSeries`, so an equal one is still shared.
- `app::ShiftForm` and `app::UnitsForm` (`AppState::shiftForm`, `unitsForm`) hold what the menu's
  "Shift…" and "Units and datum…" dialogs enter, until Apply. Both hold an `app::EditedSeries`:
  the layer, by its id and not its row, and which of its series is shown.
- **From the drop to the layer.** What happens to an output of ADCIRC between the drop and the map, and
  on which thread:
  1. GUI: `AddDataDropArea` or the file dialog gives URLs to `AddData.addFiles`, which lists the files
     and reserves their layers' ids.
  2. netCDF queue, first in line: `io::detect_file`. `AddData::on_detected` routes the file by its kind.
  3. The queue, first in line too, for a netCDF file, else the pool: `inspect_netcdf_run` or
     `inspect_ascii_run` makes the `view::RunForm`. `on_inspected` reads the file if the form asks
     nothing (go to 6), else the row needs options and the dialog opens.
  4. GUI, for each key typed: `RunFields.qml` writes a property of `RunOptions`. `RunOptions::edit`
     changes the selected file's form, and those of the run's other files, in one change of
     `AddFileListModel` (`dataChanged` once). In this order, `PlaceLooks` drops the looks whose
     question has changed and sets the timer for new ones, `SelectedFile` tells that it changed, and
     from it `RunOptions` and the pane read what they show.
  5. 300 ms later `PlaceLooks` starts the looks (`find_places`), on the queue or the pool. What they
     find goes into the forms, by a change of the list as in 4.
  6. Add: `view::plan_of` makes the plan of the form, and the queue or the pool reads the file by it
     (`AddData::read_file`).
  7. Pool: `build_station_content`. GUI: `AddData::on_content` puts what the user stated with it
     (`view::settings_of`), and `commit_in_order` gives the layer its color and adds it to
     `ProjectLayerListModel` when the files before it have ended.
- **How much later** a layer is has its unit (s, min, h or d) in a picker beside the number
  (`AmountField.units`; decision 155). It starts at hours, and choosing another keeps the number.
  `view::amount_of` picks the unit in which a shift is shown again and told everywhere
  (`layer_words::later`): the longest in which it is a whole number, else seconds, whose three
  decimals are every millisecond the settings keep. Only the dialog
  knows of units: the settings and the session files have milliseconds.
- **From the menu to the curve.** What happens between "Shift…" and the moved line, in order:
  1. `ProjectMenu` asks for a dialog (`actionRequested`), and `ProjectRow` adds the layer's
     `layerKey`; `DataPanel` passes both on. `Shell.actOnLayer` opens `ShiftDialog`.
  2. `ShiftForm` holds the text, says what is wrong with it or gives an example
     (`view::shift_example`), and on Apply makes `SeriesSettings::Fields` of it.
  3. `ProjectLayerListModel::set_series` has the layer check them against its file
     (`StationLayer::set_series`, `SeriesSettings::make`), then emits `settingsChanged(id)`.
  4. `Details` and `CompareData`, if they show a station of the layer, ask `series_plan` whether
     the series at hand still are what is wanted. The settings are part of `Derivation`, so they
     are not.
  5. On the pool, `derive_series` applies them: `core::adjusted` to each column of the file, with
     its note (`layer_words::series_note`) and its digits (`view::adjusted_digits`).
  6. `worded` makes the chart's content, of which the views draw the line. `app::full_label` adds
     the note to the series' name in the legend and the readout.
- `app::facts_of` (`mov/app/station_facts.hpp`) is the one place a `StationRef` becomes
  what the UI shows of it: name, id, source (a catalog provider or a project layer with
  its color), source token and label, type and position. MapMarks, StationSearch
  and Details use it; a source added later adds a branch there and a row in
  `Tokens.sourceStyles` (its color and glyph; test_tokens checks a row for each).
- A project station's Details come from memory: `SelectionFetch` ends with
  `InMemory{station}` (no fetch), and Details displays a `ProjectSeries` (every column of
  the station) on the pool, as it displays a fetch. Its footer names the file. A removed
  layer's station is let go (`Selection::forget_layer`).
- Search (decision 109): the source filter is `view::SearchScope` (All, each catalog
  provider, Projects; `view::search_scopes`). All includes the project layers' stations.
- Entry points: the Add data command (Ctrl ⇧ O, the menus, the Data panel's footer button)
  and the dialog's "Add more…" emit `Shell.addFilesRequested`; Main.qml opens a
  `QtQuick.Dialogs` `FileDialog` (decision 107) whose name filters come from
  `view::file_kind_table` (`AddData.nameFilters`). Where the platform has no file dialog,
  Qt's own (`QtQuick.Dialogs.quickimpl`) is shown: the package deploys it, and
  `--self-test` compiles it. `AddDataDropArea` is the overlay's drop target and its drag
  overlay; `AddDataDialog` is the list.

### 4.10 Settings

**Three parts:**
- **`view::parse_user_settings`** takes the file's key/value strings and returns
  `UserSettings` plus the values it rejected. A missing key takes its default and is no
  problem (every key is missing on a first run). A value that is unreadable or out of range
  takes its default and is reported: `SettingProblem{key, value, fault}`.
  `view::serialize_user_settings` is its inverse. Both are tested exhaustively in `view`.
  Each key has one descriptor, `SettingKey<T, Codec>{name, codec}`, which both directions
  use: `SettingsReader::read(key, fallback)` to parse, `key.entry(value)` to serialize. The
  codecs are `Choice`, `Flag` and `IntegerIn`; `IntegerIn::format` clamps to its range, so
  the file never gets a value its own parse would reject (`mov/view/settings.hpp` says how
  to add a key).
- **`SettingsStore`** (app) holds the current `UserSettings`, applies changes on the GUI
  thread and notifies.
- **`SettingsWriter`** (app) schedules writes on the settings queue.

**Reading.** `main()` reads the file once, synchronously (D87, `IniFormat`, at
`AppServicesOptions::for_user()`'s path, §4.1), as `AppServices` is made
(`app::read_settings_file`). The read gives the settings, which seed the store, and a
`SettingsReport{optional<SettingsReadError> error; vector<SettingProblem> rejected}`, which
`AppServices` keeps instead of the stale settings. The report becomes one toast after
startup (`settings_report_toast`, posted by `AppState`): an unreadable file, or the
rejected values listed in its details. `AppState` gets the report and a `const
SettingsWriter&` (it only listens to `writeFailed`).

**Writing:**
- **Debounce:** a change is written after a 500 ms quiet period (`TimerSource`), last write
  wins.
- **`flush()`** writes now and returns `QFuture<expected<void, SettingsWriteError>>`, built
  from `QSettings::status()` after `sync()`. Its failure is the caller's to show: `flush()`
  does not emit `writeFailed`.
- **A failed background write** raises one toast per session: the writer's `writeFailed`
  fires for the first debounced write that does not land; `AppState` posts the toast. Every
  failed write is logged on the queue's thread, the final one included.
- **Each write** sets every key `serialize_user_settings` names and leaves the others, so a
  newer version's keys survive.
- **When the file is rewritten.** The invariant: the file is rewritten when the current
  settings differ from the last snapshot the file is known to hold (`confirmed`), or a
  write's outcome has not come back. `confirmed` is seeded from the read when its report is
  clean, else it is unknown. So a file with rejected values, or one QSettings could not
  parse, is rewritten at quit with the defaults that replaced them, and the next start has
  nothing to tell: the "Some settings were reset" toast shows once. An untouched clean file
  is not rewritten.
- **At quit:** the teardown order of §3.4. `SettingsWriter::shut_down()` stops the debounce,
  clears queued writes (not the running one) and enqueues the final snapshot when the
  invariant asks for it. The settings queue's join runs it, and the queue's destructor never
  cancels it (D87).

**Preferences** are what the user chose. **Remembered state** is what the app noticed: the
last camera, recents, and dismissed notes. They are separate groups in the file and separate
members of `UserSettings`. Each key below is added by the work package that first reads it.

| Key | Value | Default | Kind | Scope (D73) | WP |
|---|---|---|---|---|---|
| `appearance/theme` | `System`, `Light`, `Dark` | `System` | preference | user | G3a |
| `appearance/reduceMotion` | bool: nothing moves (D147, §6.7) | false | preference | user | G20 |
| `appearance/translucentPanels` | Auto, On, Off | Auto | preference | user | G8 |
| `map/basemap` | follow theme, or a basemap id | follow theme | preference | user | G7a |
| `map/satelliteLabels` | bool: Satellite has labels (D162, §5.1) | true | preference | user | P6 |
| `map/tileCacheMiB` | 64–2047 (D98) | 1024 | preference | user | G7a (G12 shows it) |
| `defaults/units` | metric, english | metric | preference | user, applied at once (D120) | G10a, G18 |
| `defaults/hwmBreaksMeters`, `defaults/hwmBreaksFeet` | the 7 limits of the error classes of new layers of high-water marks, by the unit of their file, in meters or in feet; seven rising numbers | empty: `core::ErrorClasses`' own | preference | user | P12 of Phase 6 |
| `defaults/pairingToleranceMeters` | how far a gauge can be from a run's station to be compared with it, 1 to 10,000 m | 100 | preference | user; a session can have its own | P11 of Phase 6 |
| `defaults/displayZone` | `System`, or a zone id (IANA, or a Qt offset id such as `UTC-05:00`) | the system zone | preference | user, applied at once (D120) | G10a, G18 |
| `updates/enabled` | bool | true (D76) | preference | user | G5 (G12 shows it) |
| `state/camera` | center, zoom | (34.0, −83.5), 5.1 | remembered | user | G7c |
| `state/favorites`, `state/recents` | lists | empty | remembered | user | G11 |
| `state/recentSessions` | list of paths, the last opened or saved first, at most 10 | empty | remembered | user | P15 of Phase 6 |
| `state/updates/checked`, `…/etag`, `…/latest`, `…/url` | the last answer's time (RFC 3339), ETag, release version and page; each empty for none | none | remembered | user | G12 |
| `state/sidePanelOpen` | bool: the drawer open, the Data panel (D104) | false | remembered | user | G13a |
| `state/networkGroups` | list: the Data panel's groups the user opened or closed (D113), `+region:europe,-network:ndbc`; a group not in it takes its default, an unknown key is kept; at most 1000 keys, each of at most 80 characters | empty | remembered | user | G17 |
| `state/networkTypes` | list: every station type's switch (D122), by its token (D116), `+ndbc.buoy,-ndbc.fixed`; a type not in it is as on a first run, an unknown token is kept; bounded as `state/networkGroups` | empty: a first run, or a file from before the key | remembered | user | G17 |
| `state/firstRunDismissed` | bool | false | remembered | user | G9 |
| USGS key, Mapbox token | secrets | none | — | keychain, else app-local data (D35) | W-K |

Values that belong to a session (D73, D78), each seeded from a user default where one
exists:
- layer and type visibility: a session file carries it and, once opened, overrides
  `state/networkTypes` (D122), which is what a start without a session file shows;
- project layers and their colors;
- the selection and the query;
- the camera, which `state/camera` does not follow while a session has a file;
- the pairing tolerance (`defaults/pairingToleranceMeters`, 100 m, D71), manual pairings and the runs
  compared with the tide;
- the compared stations, their range and measure;
- the HWM breaks of each HWM layer (`defaults/hwmBreaksMeters`, `…Feet`; `core::ErrorClasses` defaults).

Values that stay with the user: theme, translucency, basemap, units and display zone
(decision 120: one setting, applied at once; a `.movs` names them for information only), favorites, recents, update and cache settings, secrets, and the harmonics file
(with H9).

**The dialog (G12).** `SettingsDialog.qml` has a rail of sections and one page per section:
Appearance, Units and time, Map, Data sources, Updates and About. `openAt(name)` shows a
section. Each page reads one view-model:
- the theme and Reduce motion: `Appearance`;
- the units and zone, applied at once: `app::DisplaySetting`, which the Details units line's
  quick menu edits too (§4.7);
- the basemap, the tile cache's size and Clear: `app::SettingsPage`;
- the USGS key: `app::UsgsKeySetting`. Its own read, `load_usgs_key` as the startup's (one
  outcome mapping), runs the first time the page shows. Save hands the key to the `Network`
  once the key is stored. Each wait is bounded (10 s): past it the page is usable again, and
  the late answer still shows. Save and Remove supersede a pending read; the latest
  operation wins, because `SecretStore` runs its operations in order. The key is never
  shown, and a keychain job's `queued` stage is not shown yet.
- the Mapbox token (Map page): `app::MapboxSetting`, read the first time the page shows or
  when a Mapbox pick needs it, and checked with Mapbox before it is stored (§5.1). Its
  waits are bounded (10 s) like the key's; a late answer is dropped. Its `usable()` token
  is what the map is made with.
- the station lists: `CatalogRefresher` (`statusLines`, `refreshNow`, `cancel`, the count);
- updates: `ReleaseCheck`.

Every link (Documentation, the project's page, a release's page) goes through
`Shell.openLink`, which lets through only `https://` pages under `Shell.projectUrl`;
`Main.qml` opens them. The map's attribution links (§5.1) are the basemap table's own
pages, opened by `Main.qml` directly.

### 4.11 Clock and timers; the release check

**`app::Clock`**: the application's is `SteadyWallClock`, a `providers::ForwardClock` as the
`Network`'s is (`docs/providers-design.md` §6.1): it moves with the steady clock, and forward after
the computer has slept. `AppServices` makes the `Network` with `clock_start = clock.now()` from its
own clock, so the app has one "now".

**`app::TimerSource`** creates single-shot timers:
- **`QtTimerSource`** uses `QTimer`;
- **`ui::FrameTimerSource`**, over it, is the chart's (`AppStateServices::chart_timers`): its zero
  delays end in the window's next frame (`docs/chart-design.md` §6.1);
- **`mov::test::ManualTime`** (`tests/support`, linked as `mov::test_manual_time`), for tests,
  is both the `Clock` and the `TimerSource`. Its timers fire when the test advances it, and
  time never goes back, even when a callback advances it again.

Every view-model that waits takes one: `SelectionFetch` (stall), `NotificationListModel`
(expiry), `SettingsWriter` (debounce), `MapCamera` (settle), `CatalogRefresher` (stall)
and `ReleaseCheck`. The keychain's bound is the key step's own (`load_usgs_key` on the
`TimerSource`, §4.5): `CatalogStartup` waits only for the step to end. No test depends on
wall time.

**`ReleaseCheck`** runs `UpdateCheck::fetch({etag})` at background priority with an explicit
30 s timeout, after `CatalogStartup::ready()` (startup phase 3) and on "Check now".
`classify_update` decides the outcome:
- **`NotModified`** keeps the stored outcome.
- **`CheckSkipped`** shows nothing, except after "Check now", where it says the check could
  not run.
- **`UpdateAvailable`** raises a toast with two actions:
  - Details shows the release notes as plain text in a dialog (B23);
  - Download calls `Qt.openUrlExternally` on `html_url`, which io restricts to the project's
    releases page (PD §6.8).

The first-run card says the check is on and links to the setting (D76).

**As built (G12).** `app::ReleaseCheck` (`mov/app/release_check.hpp`):
- **Timeout.** The 30 s is a `TimerSource` timer that cancels the kept chain; it counts as a
  skipped check. The `UpdateCheck` request itself has no timeout: its caller bounds it
  (`UpdateCheck::fetch`'s comment says so).
- **Startup.** The composition calls `start()` on `CatalogStartup::ready`. It checks when
  `updates/enabled` is on and the stored answer is at least 24 h old, or missing, or in the
  future.
- **What is stored.** The answer is `view::UpdateRecord` (time, ETag, and the latest release's
  version and page), whether that release is newer or not, so a later upgrade reads as up to
  date. A 304 moves only the time; a skipped check stores nothing. The ETag goes out as
  If-None-Match only beside the release it validated, and a record read without its release
  drops its ETag: a 304 then could confirm nothing.
- **Toasts.**
  - A background check tells only a newer release in a 200 answer. A 304 at startup is
    silent: the release was told when it came.
  - "Check now" (Settings, and the Check for updates command) always tells: up to date
    ("No newer release" on a beta), the stored release again (Download only, unless this session has its notes), or that the
    check could not run (a 304 that confirms no release included).
  - Each check withdraws the previous check's toasts.

### 4.12 Secrets (W-K)

**`SecretStore`** (app, Qt Core plus QtKeychain; `AppServices::secrets()`) keeps the USGS
key and the Mapbox token. `AppServicesOptions::for_user()` gives it the platform's keychain
(`SecretStoreOptions::for_user`); `in_directory()` gives it none
(`SecretStoreOptions::files_only`) and a `secrets/` directory, so the render self-test and
the tests never reach the user's keychain. The API is typed: `write_usgs_key` takes a
`providers::ApiKey`, `write_mapbox_token` an `app::MapboxToken` (trimmed, 1 to 1,024
bytes of `[A-Za-z0-9._-]`, never a secret `sk.` token), both validated before they reach
the store; `read_usgs_key` and
`read_mapbox_token` give back the type, in a `StoredSecret<T>` (the value if any, where it
is kept, and `plain_copy_left`), or `StoredSecretInvalid` when what is stored is not one
(written by something else; it is not deleted). The untyped text (`detail::Secret`) and the
keychain interface (`detail::Keychain`) are private to the store. The keychain write is the
second place that calls `ApiKey::reveal()` (PD §8). `MapboxToken::reveal()` has three
callers: the keychain write, `ui::mapbox_check_url` (the token check's query) and
`MapSettings::mapboxToken` (the map plugin's `maplibre.api.key`, only while Mapbox is
shown). Tests capture Qt's messages over the token's paths (the check's answers, a Save, a
start offline and online) and fail on any that holds it.

Each operation returns at once a `SecretTask<T>`: its `QFuture` and a `SecretControl`.
`stage()` says whether it waits behind another keychain job (`queued`, which the Settings
page shows), runs, or is over. `cancel()` finishes the future cancelled at once; a queued
operation then never runs, a started one runs on (a started keychain job is never deleted)
and its answer is dropped, so a write cancelled then may still reach the keychain. Each
operation has its own error variant: a read's `SecretReadError` (`KeychainRefused`,
`KeychainFailed`, `io::KeyFileError` from the fallback file's checks,
`StoredSecretInvalid`), a write's `SecretWriteError` (`KeychainRefused`, `KeychainFailed`,
`io::FileError`, `NoFallbackDirectory`), a removal's `SecretRemoveError` (`KeychainRefused`,
`KeychainFailed`, `io::FileError`). `KeychainFailed` means the keychain answered with an
error. A write that succeeded with something left undone says so in `SecretWritten`:
`plain_copy_left` (in the keychain, but the old plain-text file could not be removed) or
`not_durable` (in the file, but the directory's fsync after the rename failed).

**Policy (decisions 35 and 94).** The service is `io.github.zcobell.metoceanviewer`, the
accounts `usgs-api-key` and `mapbox-token`; the fallback files have the account's name in
`AppLocalDataLocation`. With no usable directory there (empty or relative), there is no
fallback: a write that would use it fails with `NoFallbackDirectory`. The plain-text file is
used only while **no keychain backend exists**, and never once the keychain has answered
(ok or not found) since the store was made (an atomic flag, shared by the store's copies; the
application has one store, so in effect since the process started). Any other keychain
error saves nothing and is reported; the user can retry.

| Keychain answer | read | write | remove |
|---|---|---|---|
| ok | the keychain's value; a plain-text file left over is removed (`plain_copy_left` if that fails) | the keychain has it; the plain-text file is removed (`plain_copy_left` if that fails) | the file is removed too |
| not found | the file's value, if one is left from a time without a keychain | `KeychainFailed` | the file is removed |
| unavailable, and the keychain never answered | the file's | the file, created owner-only (`io::write_key_file`, 0600, atomic) | the file is removed |
| unavailable after it answered | `KeychainFailed` | `KeychainFailed`; no file written | the file is removed; `KeychainFailed` |
| refused | `KeychainRefused` | `KeychainRefused`; no file written | the file is removed; the refusal is reported |
| failed | `KeychainFailed` | `KeychainFailed`; no file written | the file is removed; the failure is reported |

"Unavailable" (`detail::keychain_status`, constexpr and pinned by `static_assert`s):
QtKeychain's `NoBackendAvailable` and `NotImplemented`; and, on Linux only, `OtherError`
whose message says no Secret Service could be reached at all: no session bus (GIO's "Could
not connect: ..." or "Cannot autolaunch D-Bus ..."), or nothing on the bus owns
`org.freedesktop.secrets` (D-Bus's `ServiceUnknown` or `NameHasNoOwner`). Every other
`OtherError`, and every `OtherError` on macOS and Windows, is failed. GIO's two messages are
translated under a non-English GLib locale; there a missing bus is failed (nothing saved),
not unavailable. `AccessDenied` and `AccessDeniedByUser` are refused; `CouldNotDeleteEntry`
failed. The file is read with the CLI's checks (`io::read_key_file`): a regular file of at
most 4 KiB that, on POSIX, only its owner can read or write. A write also removes the
`.mov-*.tmp` files more than a minute old that an interrupted write left in the directory.

**Memory.** A secret is not wiped from memory: `std::string` and `QString` copies of it live
on the heap until they are freed and reused, and a core dump can contain them. Accepted: the
USGS key and the Mapbox token are rate-limit tokens, not credentials that guard the user's
data.

**Does a keychain call block the calling thread?** Read from QtKeychain 0.18.0's sources
(`keychain_apple.mm`, `keychain_win.cpp`, `keychain_unix.cpp`, `libsecret.cpp`,
`keychain.cpp`), and for Linux run in the container (the tests below):

| Backend | What a job does | Blocks the caller? |
|---|---|---|
| macOS Keychain | `SecItem*` on a GCD queue; the result is queued to the main thread | No. A prompt (the legacy keychain asks when the app's signature changes) waits on the GCD thread. Not run here. |
| Windows Credential Manager | `CredReadW`/`CredWriteW` on the calling thread, `finished` emitted synchronously | Yes, for an RPC to the credential service. |
| Linux, libsecret (GNOME, KeePassXC, …) | asynchronous; callbacks on the thread's GMainContext | The first job of the process picks the backend: `QDBusConnection::sessionBus()` connects synchronously, and without libsecret (or on KDE) each of kwalletd6 and kwalletd5 gets a synchronous D-Bus ping with a 25 s timeout. Worst case: over 50 s. |
| Linux, KWallet | `QDBusPendingCallWatcher` | No, but the wallet's open waits for the user to unlock it, without a timeout. |

So Windows and Linux can block the thread that starts a job, and KWallet can hold a job for
as long as the user does not unlock. Every job, and every access to the fallback file, runs
on the **keychain thread** (`mov/app/detail/keychain_thread.hpp`): a `QThread` with its own
event loop, never the GUI thread. Its queue runs one task at a time, in the order posted, so
a job waiting for an unlock holds every later one (`stage()` says `queued`; callers bound
their wait, below). There is one per process, because QtKeychain's job queue is a
process-wide singleton created on the thread of the first job: a second thread would leave
the queue on a finished thread, and every later job would hang. The QtKeychain backend ends
the process (`qFatal`) if a job is made anywhere else. A job is a child of an object on that
thread; its `finished` is connected with the job as context, so macOS's main-thread emission
is queued back.

**Teardown.** `AppServices` stops nothing for it. The thread starts with the first operation
and stops in `~QCoreApplication` (`qAddPostRoutine`), after `AppServices` is gone:
1. no operation is queued from then on (each finishes cancelled at once);
2. the queued tasks run on, in order, until the queue is empty or 2 s have passed;
3. the join waits at most 2 s more (`QThread::wait` with a deadline, the one marked join of
   the `no_blocking_calls` gate, §3.4). A thread still inside a blocking keychain call is
   left running, never destroyed, with a warning in the log, and told to quit: it ends
   when the call returns, running nothing more;
4. every task not finished is abandoned: its future finishes cancelled.

So quitting waits at most 4 s for the keychain. What can be dropped: a write still queued
after the drain bound, and the answer of a job still running. A write abandoned while its
job ran may have reached the keychain, or not; nothing tells the user, who sees the key
missing at the next start. If the `QCoreApplication` is never destroyed, the thread is left
running at exit, not destroyed.

**Bounded waits.** `bounded(future, timers, context, bound)` (`mov/app/within.hpp`), on the
calling thread (`context` must live there), gives a `Bounded<T>`: `within_bound` finishes
with the answer or `TimedOut` when the bound passes first, and `answer` with the answer
whenever it comes. A cancelled operation cancels both at once; the context's end cancels
both. Any caller of the store can use it.

**At startup** `load_usgs_key(store, timers, context, 5s, on_key)` is `bounded` over
`read_usgs_key` and returns a `UsgsKeyLoad`: `ended`, the key step's end, which finishes at
the answer or at the bound, whichever comes first; `answer`, the read's answer whenever it
comes; and the read's `control`. Both carry a `UsgsKeyOutcome`, the five-way outcome the
Settings page shows: found (with the storage), absent, unusable (stored but not a key),
failed (with the `SecretReadError`), or timed out (`ended` only). A key goes to `on_key`
whenever it is found, in time (before `ended` finishes) or after the bound (decision 95). So
`CatalogStartup` (§4.5) does not own the key: its key step (`app::stored_usgs_key`) gives
`on_key` (`app::usgs_key_sink`, which calls `Network::set_usgs_key`) to the read and waits for
`ended` with its other startup work, never longer than the bound. A late key reaches the
Network for the requests that follow. The composition root holds the `UsgsKeyLoad` for the
session. Cancelling the read, or the context's end, cancels both futures at once, and
`on_key` is not called after.

**Tests** (`tests/app/test_secret_store.cpp`, `test_keychain_backend.cpp`,
`keychain_teardown.cpp`):
- the policy over a fake keychain (`tests/app/fake_keychain.hpp`) on the real keychain
  thread: each row of the table, each call on the keychain thread, the plain copy removed
  (and a copy that cannot be removed reported as `plain_copy_left`), no fallback directory,
  a stored value that is not a key;
- decision 94: a keychain that answered and then says unavailable writes no file;
- the queue: a keychain call that blocks its thread (spinning) while `read_usgs_key()`
  returns, a timer of the calling thread fires and a second operation returns `queued`,
  then both settle in order; three operations in order, a queued one cancelled (it never
  reaches the keychain), a running one cancelled (its answer dropped, the next runs);
- the fallback file: created 0600 (also under umask 0277, over a 0644 file, and when the
  directory's fsync fails: written, `not_durable`, in io), a file others can read or write
  refused, a directory that cannot be made, stale temporary files swept;
- `bounded` with `ManualTime`: in time, late (the answer still delivered), the work
  cancelled (both at once), the context's end; `load_usgs_key`'s outcomes and its sink (the
  key there before `ended` in time), the step ending at 5,000 ms (not 4,999) with the late
  key still reaching `set_usgs_key` and a USGS request through the sink, a cancel and the
  context's end (nothing reaches the sink after);
- the stop (`keychain_teardown.cpp`, its own `main`, two runs): a job the keychain never
  answers and one queued behind it, then the `QCoreApplication` destroyed: both futures
  cancelled, the queued job never run, a later operation cancelled at once; and a job
  blocking the thread, which is left running with a warning;
- no secret in any Qt message, from any thread, through each path;
- the real QtKeychain on Linux, three times: with no session bus (unavailable, so the
  file, for real; its message pinned), on a private bus without a Secret Service (nothing
  to activate: unavailable, the file), and against gnome-keyring's Secret Service on a
  private bus in a scratch home (`tests/app/with_private_keyring.sh`, which checks that the
  service's owner is the daemon it started). Neither reaches the user's keychain; the real
  case uses the service `io.github.zcobell.metoceanviewer.tests`, runs on Windows against
  the Credential Manager when `MOV_TEST_REAL_KEYCHAIN=1` (CI's Windows job), and skips on
  macOS, where a test binary's access may prompt. CI's Linux jobs and the dev image set
  `MOV_REQUIRE_PRIVATE_KEYRING=1`, so the private-bus runs fail instead of skipping when
  their tools are missing;
- `metoceanviewer --self-test=keychain` (a write, read and removal under the test service,
  failing unless the keychain itself answered), in the build tree and from the AppImage
  (`packaging/smoke-test.sh`), both on a private Secret Service.

Not run here: macOS and Windows (built only by CI; xwin's clang-cl builds the Windows path),
KWallet, and a keychain that prompts.

---

## 5. Map

### 5.1 Basemaps

- **Styles.** Light mode uses OpenFreeMap `positron`; dark mode uses OpenFreeMap `dark`
  (D61). The skeleton's `liberty` (`src/ui/qml/Main.qml:18`) becomes one of the user's
  choices.
  - Every style the user can pick is listed in `maplibre.map.styles`, so each one is a map
    type, and switching sets `activeMapType` without recreating the map.
  - `map/basemap` either names one basemap for both themes, or follows the theme.
  - Each basemap's attribution is shown at the bottom right, each part a link to its page.
- **Mapbox** (D3, D81; G7d). Esri is dropped (D111).
  - **Terms, as checked on 2026-12-21.** Sources: the [Product
    Terms](https://www.mapbox.com/legal/product-terms) (the PDF dated 2026-10-20), the
    [Terms of Service](https://www.mapbox.com/legal/tos), [Attribution
    requirements](https://docs.mapbox.com/help/how-mapbox-works/attribution/), [Mapbox in
    MapLibre](https://docs.mapbox.com/help/dive-deeper/mapbox-in-maplibre/) and
    [Pricing](https://www.mapbox.com/pricing). They allow the use, with conditions:
    - The renderer. Mapbox documents using its APIs from MapLibre. A renderer that is not
      one of its own bills each tile request (Product Terms 2.8.3). The user's own account
      pays: 200,000 vector tile requests a month free, then $0.25 per 1,000; the satellite
      styles' raster tiles count apart, 750,000 a month free, then $0.25 per 1,000 (read
      2026-12-27).
    - Attribution (1.4.1–1.4.3) must be prominent. It is the Mapbox logo, "© Mapbox"
      linked to `mapbox.com/about/maps`, "© OpenStreetMap" linked to
      `openstreetmap.org/about`, and "Improve this map" linked to `mapbox.com/map-feedback`
      at the lower right. The logo may not be restyled. With a third-party library it may
      sit in another corner. A satellite style also needs "© Maxar" linked to
      `maxar.com` (read 2026-12-27).
    - Caching (1.9(v), 2.8.1). The device may cache Mapbox content for at most 30 days, on
      the same device, filled only from the Mapping APIs, with no redistribution. Our
      ambient cache keeps tiles up to 2,047 MiB with no age limit, so the Mapbox map uses
      none of it.
    - The token is the user's (ToS: the end user is responsible for their API keys).
  - **Provisional calls, owner to confirm:** G7d-1 to G7d-8 in the plan's §6 (D112): the
    terms' readings (GPL, the Licensed Application, layers over the map), the v10 styles,
    the logo's source, the memory-only cache, a check at each start, and the probe outside
    `providers::Network`.
  - **The styles offered (D148, D162).** Each name is the same in the map's menu and in Settings:

    | Name | Style | `map/basemap` |
    |---|---|---|
    | Mapbox | `light-v10`, or `dark-v10` in the dark theme | `mapbox` |
    | Mapbox Streets | `streets-v11` | `mapboxStreets` |
    | Mapbox Outdoors | `outdoors-v11` | `mapboxOutdoors` |
    | Mapbox Satellite, "Labels" off | `satellite-v9`, imagery alone | `mapboxSatellite` |
    | Mapbox Satellite, "Labels" on | `satellite-streets-v11` | `mapboxSatelliteStreets` |

    Satellite is one choice with a check box, "Labels" under it in the map's menu and "Labels on
    satellite" under the picker in Settings, enabled while Satellite is picked. The box is on at
    first, since place names help to find a station, and `map/satelliteLabels` remembers it while
    another style is picked. `map/basemap` still names the real style, and where that is one of the
    two, it decides: a file from before the box keeps its map. `view::map_styles` is what the
    pickers list, `view::BasemapChoice` the pick and its labels. All else, such as the token, the
    attribution and the cache, goes by the real style.

    The versions are those MapLibre Native's own Mapbox configuration lists
    (`TileServerOptions::MapboxConfiguration`); newer ones have not been tried.
    One service has them all, so a pick of another changes the map type only: the map is not made
    again and the token is not asked about. The plugin loads the picked style alone.
  - **Satellite tiles.** MapLibre turns the source `mapbox://mapbox.satellite` into a TileJSON
    request, and asks for its tiles with `@2x` where the source's tiles are 512 px, or 256 px on a
    screen whose pixel ratio is above 1. MapLibre's Qt build decodes them with Qt's image plugins,
    and Mapbox answers for `mapbox.satellite` in JPEG whatever the URL asks. So the packages need
    Qt's JPEG plugin (`--self-test` checks it); there is no WebP plugin, and none is needed. Test:
    `tests/ui/test_mapbox_tiles.cpp`, against a local server in Mapbox's place.
  - **As built.** `view::basemap_table` has one row per basemap, with its service, its light
    and dark styles, whether it is imagery, its attribution links and its logo.
    `view::basemap_service_table` says whether a service needs a token and may use the disk cache
    (D105: one table each). `Basemap::mapbox` has two styles and follows the theme by itself (D61);
    the others look the
    same in both themes. A Mapbox pick
    shows the theme's OpenFreeMap basemap until the token is usable
    (`view::resolve_basemap`'s `access_token_usable`).
    - The token is `app::MapboxSetting` (Settings › Map). It is stored through `SecretStore`
      (§4.12), never in the settings file. Save asks Mapbox first
      (`app::MapboxTokenCheck`): a token Mapbox refuses is not stored; one Mapbox could not
      be reached for, or whose answer said neither, is stored. A stored token is read when
      a Mapbox pick needs it, once per pick, so a keychain that does not answer is not
      asked again behind the user's back; its late answer still applies.
    - **A start with a stored token (D117).** The token is usable at once (`Checking`), so
      the map is made with Mapbox while Mapbox is asked. Accepted, or unverified (an answer
      that is neither, such as a 5xx or a 429), it stays. Refused, the map shows
      OpenFreeMap with the refusal's toast. Not reached (no HTTP answer within the check's
      15 s), the map shows OpenFreeMap, which has a disk cache, with a toast that says
      Mapbox cannot be reached; the token is asked about again after 30 s, then after waits
      that double up to 10 minutes, and at once when Qt's `QNetworkInformation` says the
      network is back. The map switches to Mapbox when Mapbox answers. Trade-offs: an
      offline start makes two maps (Mapbox's, then OpenFreeMap's), each start spends one
      Styles API request on the user's account, and a revoked token draws Mapbox's empty
      map until the check answers. `MapSettings::basemapSettled` holds the map back at the
      start while a Mapbox pick's token is read (at most 2 s), so a start makes one map,
      not OpenFreeMap's first.
    - **The check** (`ui::MapboxProbe`): one GET of the light style from the Styles API,
      with the token in the query, decided on the headers: 200 is accepted at once and the
      body is not read; 401 or 403 is a refusal only when its body (read up to 4 KiB) is
      Mapbox's JSON error (an object with a string `message`), since a filtering proxy's
      403 says nothing of the token; any other status is unverified; no answer is
      unreachable. It follows no redirect, retries nothing (a 429 is not sent again on the user's
      account) and has one deadline of 15 s for the whole check. The deadline is counted in ten
      parts of 1.5 s, each of which ends when the GUI thread's loop hears of it. The reason is that
      making the map at the start blocks the thread, and no answer is heard meanwhile: with one
      plain timer a refused token would then pass for a server out of reach. Counted in parts, a
      stretch without a turn of the loop costs one part at most. A check ends within 15 s plus ten
      times the longest such stretch. A 403 without its whole body by then is unverified.
      `cancel()`, called when a check is superseded and when `MapboxSetting` goes, aborts it
      unanswered. It is outside `providers::Network`; providers-design P1 records the exception.
      `ui::CompositionRoot` owns it, chosen by its second argument (`MapboxApi` for the
      application; `NoMapboxCheck`, which asks nobody and answers unverified, for the
      self-test and the tests).
    - `app::MapSettings` gives QML the service, the map type, the attribution links, the
      logo and its accessible name, the token, `diskCache` and `fallback` when the pick
      cannot be shown. While the token is missing, refused, unreadable, kept by a keychain
      that refused to remove it, or Mapbox cannot be reached, a warning toast says which in
      plain words, with "Use OpenFreeMap", which follows the theme again
      (`MapSettings::followTheme`), and "Open Settings", which opens Settings › Map
      (`settingsRequested`). A new reason replaces it, a further pick of a Mapbox basemap posts it
      again, since the first may have left, and a Save under way leaves it up until the verdict.
      Settings › Map shows the same choice. The token field keeps
      its text until the token is stored.
    - The plugin is set once per map, and a Mapbox map's parameters (`maplibre.api.provider:
      "mapbox"`, `maplibre.api.key`) differ from OpenFreeMap's. So the map
      (`StationMap.qml`: an Item around the `MapView`, since MapLibre's attached style finds
      its map only on a `MapView` or a `Map`) sits in a `Loader` in `Main.qml`, which makes
      it again when the service or the token changes. The cache parameters come from
      `MapSettings::diskCache` (`view::BasemapServiceInfo::disk_cache`):
      `maplibre.cache.memory` when false, so the plugin opens no database. `follow()` reads
      the old map's camera (`MapCamera::openingCenter`/`openingZoomLevel`) and focus before
      the old map goes, and the new map opens there (`StationMap`'s `openingCenter` and
      `openingZoom`), with the focus as it was (quiet after a press, with its ring after a
      key). A flight under way ends where the map was. The selection, the station and
      project layers are bindings to app models, so they survive by construction.
    - A style that fails to load and then loads (MapLibre retries it) keeps the station
      layers: the overlay port patches the plugin, which otherwise applied the queued style
      parameters to the failed style and none to the one that loaded
      (`cmake/vcpkg-ports/maplibre-native-qt/portfile.cmake`, port-version 5). The
      map-layers case "A basemap style that loads late still shows the stations" fails on
      the unpatched plugin: the style draws, the stations do not.
    - A view that shows only the style's background stays drawn (port-version 6). MapLibre
      took its shader program for still set after Qt Quick had set its own, so on the
      unpatched plugin OpenFreeMap's empty land went blank (#e6e6e6, in the dark theme too)
      from about zoom 13. Test: "The main window renders its map with MapLibre"
      (`tests/ui/test_main_window.cpp`).
    - A map that moves takes no more memory with each frame (port-version 7). Under OpenGL (Linux,
      Windows) the unpatched plugin leaked the `QSGTexture` wrapper of every map frame, about half a
      kilobyte of heap: 32 MB over 63,568 frames of a moving map. The patched one leaks nothing over
      74,630. Test: the map's gui tests under LeakSanitizer (preset `asan-qt`).
    - `MapAttribution.qml` shows each part as a link (`Accessible.Link`) and the logo beside
      them, on the map. The satellite styles' four links and logo fit the least window (960 × 600),
      clear of the scale bar, the controls and Details (`test_map_layers.cpp`).
    - Tests: `tests/view/test_basemap_constexpr.cpp`, `tests/app/test_mapbox_setting.cpp`,
      `tests/app/test_map_settings.cpp` and `tests/ui/test_mapbox_probe.cpp` (against a
      local server, one that never answers too). `tests/ui/test_map_layers.cpp` switches to
      Mapbox and back with local styles: the camera, the markers, a project layer, the
      selection label and the focus stay; it starts a Mapbox user online (one map, no
      `maplibre.db`), offline (OpenFreeMap and the toast, then Mapbox when the server comes
      up) and refused, and loads a style late; it goes through Mapbox's styles on one map, a raster
      one of JPEG tiles among them, and starts on Satellite with a request for that style alone.
      `tests/ui/test_mapbox_live.cpp` (label live) runs only with `MOV_MAPBOX_TOKEN`.
- **As built (G7a).** `view::basemap_table` (`basemap.hpp`) lists OpenFreeMap's three, and
  `view::resolve_basemap` picks one from `map/basemap` and the theme. `app::MapSettings`
  gives QML the style URLs (`styleUrls`), the basemap's map-type index (`mapTypeIndex`),
  its attribution, and the cache parameters below. `Main.qml` gives the plugin the URLs
  as a JavaScript array (a string it would split on commas), and sets `activeMapType`
  from `mapTypeIndex` once the plugin lists its map types, and again on every change; an
  index past the listed types is a warning. The map's cache directory is `map/` in
  `CacheLocation` (`AppServicesOptions::map_cache_dir`); the app stops at startup if Qt
  cannot name that location, rather than use a relative path.
- **Cache** (D86):
  - `maplibre.cache.directory` is `CacheLocation/map/maplibre`;
  - `maplibre.cache.size` comes from `map/tileCacheMiB`. The plugin reads it with
    `QString::toInt`, so it takes at most 2,147,483,647 bytes; the setting's range,
    64–2,047 MiB with 1,024 by default (D98), stays within that: `view::TileCacheMiB`
    holds only a value in the range, and the settings parser rejects a value outside it
    like any other;
  - `maplibre.client.name` and `client.version` are the app's.
  - All are read once, when the map is made: a new size applies at the next start.
  - Settings › Map's "Clear now" empties the running map's cache at once (D103). As built
    (G13a): `SettingsPage::clearTileCache` asks an `app::TileCacheClearer`, a seam that ui
    implements (`ui::MapLibreTileCacheClearer`), so no MapLibre header reaches app. It calls
    `QMapLibre::movClearAmbientCache`, which the overlay port compiles into QMapLibre::Core
    (`cmake/vcpkg-ports/maplibre-native-qt/mov_ambient_cache.*`; QMapLibre exports none of
    MapLibre's storage API). That function gets the database file source from
    `mbgl::FileSourceManager` with the map's cache path (`<directory>/maplibre.db`, as the
    plugin names it) and size, the same source the map holds, and calls
    `DatabaseFileSource::clearAmbientCache()`. MapLibre answers on its database thread;
    the answer is posted to the GUI thread, which also drops the last reference to the
    source. `SettingsPage.tileCacheClear` (Idle, Clearing, Cleared, Failed) drives the
    hint under the button; a failure is logged with MapLibre's reason. G12's startup step
    and its `state/tileCacheClearPending` are gone: the key is in
    `view::retired_setting_keys`, so the parser ignores a leftover one and the settings
    file removes it at its next write. Tests: `tests/app/test_settings_page.cpp` (a fake
    clearer; the leftover key) and `tests/ui/test_main_window.cpp` (rows put into the
    running map's database are gone after Clear). The size on disk is not shown yet. It need not cover
    `sprites/`: a damaged sprite is written again and older renderings are deleted
    (§5.5).
- **Offline**, an OpenFreeMap map shows the tiles its disk cache holds, and its
  background color elsewhere; the stations draw as ever. A Mapbox pick shows OpenFreeMap
  while Mapbox cannot be reached (D117): Mapbox's map keeps no disk cache.
- **A theme or basemap switch reloads the style.** That re-parses every GeoJSON source in one
  sync (§2.1), so the station layers are not "set once per launch". G7a measures the stall
  of a theme switch with every layer installed.

### 5.2 Station types and layers (D70)

**Types.** `core::station_types<P>(const Capabilities<P>&) -> TypeSet` assigns each catalog
station one or more types. It lives in `core` because the CLI's `stations list --type` uses
the same table (D70, D77); only the default visibility is `view`'s. A station is drawn when
any of its types is on.

A type's token is network-qualified (plan decision 116): the provider's token, `.`, and the
type's name, so two networks may each have a `water_level`. The tokens are the GeoJSON
property names below, `StationLayers.shownTypes` and what a session file will store; the CLI's
`--type` also takes the bare name (CLI §4).

| Provider | Type (token) | Rule | Default |
|---|---|---|---|
| CO-OPS | Water level (`noaa_coops.water_level`) | `observed` not empty | on |
| CO-OPS | Meteorological (`noaa_coops.met`) | `met` not empty | on |
| CO-OPS | Air gap (`noaa_coops.air_gap`) | `air_gap` | on |
| CO-OPS | Tide predictions (`noaa_coops.predictions`) | no observed, met or air gap, and `predictions` is `any_interval` | **off** |
| USGS | Stream gauges (`usgs.stream`) | every site | on |
| NDBC | Buoys (`ndbc.buoy`) | `platform_type` `buoy`, `tao`, `dart` or `usv` (`core::ndbc_buoy_platforms`) | on |
| NDBC | Fixed stations (`ndbc.fixed`) | any other `platform_type` | on |

A gauge with predictions stays a gauge, and its predictions are a series in Details (D60). The
predictions type holds only harmonic stations without a gauge, about 1,020 (D70). Subordinate
stations serve high and low waters only, which v5.0 refuses at every interval (§2.1), so they
stay out. HE §9.2's harmonics-file stations join the type with H9. The NDBC snapshot of
2026-12-13 (1,317 stations) has these `platform_type` values: `fixed` 710, `buoy` 438,
`oilrig` 54, `tao` 48, `dart` 36, `other` 29, `usv` 2. So 524 are buoys and 793 fixed
stations; every value is one of the seven, and none is empty.

**Catalog change (GC).** Today, `merge_station_lists` leaves out prediction stations that are
in no other list (`src/io/include/mov/io/wire/coops_catalog.hpp:44-48`). GC changes this:
- `io`:
  - `parse_prediction_stations` keeps `name`, `lat` and `lng`;
  - `merge_station_lists` keeps the harmonic ones as entries with only
    `predictions: any_interval`. That is at most about 1,020 stations: 1,260 type R less the
    238 gauges.
- `providers`: the CO-OPS catalog plan fetches `datums.json` for them too, so the datum rule
  of §4.7 has something to offer. That is about 1,000 more requests per refresh; GC measures
  the refresh time.
- **Unchanged:** the catalog format already holds such a station (SC §6.1: every member
  optional).
- **Updated:** the snapshot, SC §10 (the CO-OPS build) and the counts in SC §12.
- **CLI** (D70): `stations list` lists every type by default and gains `--type T[,T...]`,
  taking the type tokens of the table above or their names (`water_level`). A station is
  listed when it has any of the given types. A token or name that is unknown, or not one of
  the provider's types, is a usage error naming the provider's types. The text and CSV outputs gain
  a `types` column; the JSON output has none: it stays a valid catalog file, whose stations' types
  follow from their capabilities.

**Sources and layers** (S7). There is one GeoJSON source per provider (three), plus one for
the project layers (as built in G13: one source of every project layer's stations, each
feature marked `{"layer_<id>": true}` by `view::project_property`, and since P4 `ring_2`, `ring_3`
or `undrawn` where rings nest, so that to show or hide a layer can change the data; and one circle
layer whose filter and stroke colors are keyed by that property; MapLibre Qt's style parameters are
declared once, so a layer added or removed changes the data, not the parameters). Each feature
carries one boolean property per type it has, and `active: false` for a USGS site that is not
current (D92; the rule is under **Payload** below):

```json
{"type":"Feature","geometry":{"type":"Point","coordinates":[-87.2112,30.4044]},
 "properties":{"noaa_coops.water_level":true,"noaa_coops.met":true}}
```

There is one style layer per visual kind. Its `FilterParameter` is built from the enabled
types, for example
`["any", ["==", ["get", "noaa_coops.water_level"], true], ["==", ["get", "noaa_coops.met"], true]]`
(`get` takes the name whole: the `.` is not a path).
When every type of a layer is off, its `visibility` is `none`.

Why one source per provider rather than one per type:
- **Parse cost** grows with features and bytes (§2.2: 0.1 s at 20,000 features, 0.25 s at
  45,000).
- **Per-type sources would duplicate stations.** Most CO-OPS water-level stations also have met
  sensors, so they would appear in two sources, and every style reload re-parses every source.
- **Toggles cost no parse with a filter.** Per-type sources would toggle by visibility and
  avoid a re-parse too, but with duplicated data.
- **The source count stays small.** The parse frame is per source and the largest is USGS
  (16,902 features, one type), so splitting CO-OPS or NDBC by type gains nothing.

G7a measures the cost of a filter change. If USGS's single install frame is over 100 ms in
the dev container, G7a splits it into sources of about 4,000 features each (in index order),
installed one per frame. That does not help a style reload, which re-adds every source in one
batch.

Draw order, bottom to top. Every layer sits above the basemap's labels. `view`'s
`catalog_layer_table` (`station_layer.hpp`) holds layers 1 to 4, topmost first, with each
one's marker and the types it may draw, and pick ranks layers by it (§5.3). The map glue
takes each layer's marker kind and types from it; `StationMapStyle.qml` declares the
layers in its order, bottom to top, which `test_station_map_style.cpp` checks against the
table.

| # | Layer | Style |
|---|---|---|
| 1 | CO-OPS predictions | circle: `Tokens.coops` outline, no fill |
| 2 | USGS | circle in `Tokens.usgs`, `Tokens.markerStroke` stroke, opacity from `active`; glyph symbol from zoom 9 (D99) |
| 3 | NDBC | as USGS, in `Tokens.ndbc` |
| 4 | CO-OPS gauges | as USGS, in `Tokens.coops` |
| 5 | high-water marks, and over them project stations | circle: a disc in its class's color (`docs/phase6-design.md` §4.5); circle: a ring in the layer's palette color, no fill (D108). Over satellite imagery the ring's fill is a circle under the marks |
| 6 | compared stations' halos and rings | one source, with a feature for each member; one circle layer for the halos and one for the rings, and above them the same two for the highlighted member |
| 7 | hover | one-feature source, ring; over imagery, on a halo |
| 8 | selection | one-feature source, ring in `Tokens.selectionRing`; over imagery, on a halo |
| 9 | compared stations' letters | the same source as 6; symbol, a sprite for each slot and theme |

**Payload.** `view::build_station_payload(const io::Catalog<P>&)` (one overload per
provider; the types come from `core::station_types`, once per station) runs on the pool
and returns `BuiltPayload{geojson, payload}`: the part consumed once and the part kept.
- `geojson` (`std::string`): the map source, converted once and dropped;
- `payload`, a `StationPayload` kept with the layer: `index` (`core::PointIndex`) and
  `stations` (`std::vector<PayloadStation>`, each a `StationRef` and its `TypeSet`).

**Invariant:** feature *i* of `geojson`, point *i* of `index` and `stations[i]` are the
same station. Only this function builds a payload, and its test checks the invariant on
every catalog fixture and on the three snapshots. A station without a type (a CO-OPS
station that serves nothing v5 offers) is never drawn, so it is left out of the payload
(D91). A project layer's `ProjectPayload` (`view::build_project_payload(LayerId,
span<const Location>)`) has the same shape without types; its features carry the layer's
property (G13).

A USGS site is `active: false` when none of its series is current (D92): a series is
current when it has no last day, or a last day at most 30 days before the day the catalog
was generated (`core::usgs_site_current`, beside `station_types` so the CLI can use it).
A last day is the day of the last value, so "no last day" alone would end every site a day
after the catalog was fetched.

`app::build_layer` converts `geojson` from `std::string` to `QString` on the pool, in the
same task that builds the payload, and drops the UTF-8 text; `ProviderLayer` keeps the
catalog, the `StationPayload` and the `QString`. The GUI thread hands that `QString` to the
`SourceParameter`, which transcodes it back to UTF-8 (§2.1). G7a measures both passes.

**Expressions and colors.** Paint and layout expressions are built in the map glue from
`Tokens.mapPalette` and from the radius table that `view` exports. A theme switch is a paint change.
MapLibre reads CSS colors, and QML's `#AARRGGBB` is read differently, so the glue's
`css(color)` writes `rgba(r, g, b, a)`.

**Over satellite imagery** (D148; `view::BasemapInfo::imagery`) the ground may have any color and
brightness, so what lies on it is drawn for the basemap, not for the theme:
- **Light marks in both themes.** `StationMapStyle.qml` takes its colors from
  `Tokens.mapPalette(dark)`, and over imagery from the light one. A marker is then a dark fill in a
  white edge; one of the two tells it from any ground. Measured on the medians of patches of the
  USGS National Map's imagery (the better of fill and edge, the CO-OPS blue):

  | Marks | ocean `#0a1531` | bay `#364350` | shelf `#295890` | forest `#535d42` | field `#a28f7e` | city `#a3a597` | beach `#edeae5` | cloud `#ffffff` |
  |---|---|---|---|---|---|---|---|---|
  | light | 18.0 | 10.1 | 7.3 | 7.0 | 3.1 | 2.5 | 4.3 | 5.1 |
  | dark | 5.3 | 3.0 | 2.3 | 2.4 | 5.4 | 6.7 | 13.9 | 16.7 |

  The two colors have 4.9:1 on each other, so the edge itself can be seen even on the city's gray.
- **A halo under the rings.** The hover's and the selection's ring are one color, which on forest or
  shelf water had 1.1 to 1.4:1. Over imagery each lies on a halo of the marker's edge color (layers
  `hover-ring-halo` and `selection-ring-halo`, hidden elsewhere), which fills the gap to the marker
  and shows 1 px outside: the marker's ratios above. The compared stations' marks have their halo on
  every basemap.
- **White inside the hollow markers**, CO-OPS predictions and project stations, for the same reason.
- **The attribution's box and the scale bar** are at `Tokens.imageryOverlayOpacity` (0.9) instead of
  `mapOverlayOpacity` (0.8), at which their text fell to 3.5:1 on a cloud in the dark theme; at 0.9
  it has 4.5:1 on every ground above. They keep the theme's colors.
- The map's focus ring has an inner line of the surface's color.

`test_tokens` checks the ratios, `test_station_map_style.cpp` the paints.

**No clustering** (D64). Circles shrink with zoom through the radius table.

**As built (G7a).**
- **Glue.** `src/ui/map/` (`mov_ui_map`, part of `ui`): `StationStyle` builds every
  expression from `view`'s tables (`css()`, `layer_filter`, the circle and glyph layouts and
  paints) and gives every style id (`style_ids`: layer, source, image, sprite name), and
  `GlyphSprite` draws the sprites (§5.5). Which part of a marker's look is `view`'s, the
  glue's and the QML's is written in `station_style.hpp`; the source → color table is
  `MapPalette.sources` and the source → icon table `Tokens.sourceStyles`, both in the Design
  module (G13), which `StationMapStyle.qml` reads by each source's token. `StationMapStyle.qml`
  is the
  `MapLibre.style` of the `MapView`: a `SourceParameter` per catalog provider bound to its
  `StationLayers.source(token).geoJson` (an empty FeatureCollection until a layer is installed,
  because the plugin never re-adds a layer whose source was missing), the images, the
  layers in the order above and their filters. The plugin re-applies all of them, in that
  order, whenever the basemap's style loads.
- **From the tables (decision 105).** The QML names no provider and no layer:
  `build()` makes every parameter once the `Style` is complete, in the plugin's order,
  from two lists of values: `StationStyle.sources` (a `mapSource` per `view::network_table`
  row: one source, and a glyph sprite and image where the provider has a glyph) and
  `StationStyle.layersBottomUp` (a `mapLayer` per `catalog_layer_table` row: a circle
  layer, and a glyph layer over a gauge, with the layer's filter, layout and paint). QML
  passes no row number back to C++; a layer names its source by value, and
  `StationLayers.source` and `Tokens.sourceStyles` are looked up by the provider's token.
  The
  style ids are derived, not written: a source and a sprite are the provider's token
  (`noaa_coops`, `usgs`, `ndbc`), an image `glyph-<token>`, a circle layer
  `<token>-<marker kind>` (`noaa_coops-gauge`, `noaa_coops-prediction`) and its glyph layer
  that plus `-glyph`. A layer's source is its table row's provider, the one pick reads the
  payload of, so drawing and picking cannot disagree (§11 item 5).
- **Markers** (the approved mockup, A2): a circle whose `circle-radius` plus its stroke is
  `view`'s radius, so picking (§5.3) sees what is drawn. Radius and stroke are both linear
  between the radius table's stops, so their sum is `view`'s radius at every zoom. The
  stroke is 1 px (1.5 px for the prediction ring) at the stops up to zoom 8 and 2 px from
  the zoom-9 stop; between 8 and 9 it grows linearly with the radius. A `static_assert`
  keeps a circle inside the stroke at every stop of every kind, and the glyph's zooms on
  the gauge's stops with room for it. A USGS site that is not current is drawn
  at 0.45 opacity. The radius table grew above zoom 8 to the mockup's 22 px marker (radius
  9 at zoom 9, 11 at 12, 12 from 16; predictions 7, 8.5, 9.5); at zoom 8 and below it is
  unchanged.
- **Glyphs.** The provider's Material Symbol (`waves`, `water_drop`, `sailing`) in
  `Tokens.textOnAccent`, a 13 px sprite drawn at 10 px at zoom 9 and full size from zoom 12
  (style zooms; Qt Location's `zoomLevel` is one more).
  They start at zoom 9 (D99): at zoom 8 the marker is 10 px across and a glyph does not
  fit in it. The glyph layers filter like their circles.
- **Project layers (G13):** a ring in the layer's color (a slot of `Tokens.projectPalette`, or
  the user's own: `Tokens.layerColor`), no fill, at the `project` radii, above every catalog layer (decision 108: a user's own
  stations are never hidden under a catalog's; pick tries them first). Each color has
  3:1 on its theme's basemap (test_tokens). A hidden layer is filtered out. Hover and
  selection came with G7b (§5.5). Where several shown layers have a station at one position (to
  1e-5°, about a meter), their rings nest (`view::nest_rings`, P4): the first layer's is as wide as
  ever, each later one 3 px wider, and of more than three the last three are drawn. A click there
  still lists all of them (`view::markers_here`), and the layer's row says how many of its stations
  "lie under later layers". The feature
  says which it is (`view::project_feature`), `circle-sort-key` puts the inner ones on top, and the
  rings of hover, selection and compare go around the widest (`widest_ring` of the mark's feature).
  A color of the user's own is not checked for contrast.

**Measured (G7a).** `tests/ui/bench_map_layers.cpp`, a hidden benchmark: the main window
with the bundled catalogs and local one-color basemaps. Host: dev container, Release build
(`release` preset with `MOV_ENABLE_QT=ON`), Xvfb 24-bit with Mesa llvmpipe (OpenGL), the
threaded render loop, a 1280 × 800 window at ratio 1, Xeon E5-2696 v4, 20 threads,
2026-12-18. Two runs; each cell is the range over them. The GUI frame intervals count idle
gaps too. A third run, with `qt.scenegraph.time.renderloop` logging, is quoted only for the
slow-pan diagnosis below. "Sync" is the render thread's scene-graph synchronization, which
the GUI thread waits for and in which the plugin applies style changes. "Swap" is the render
thread's buffer swap, where llvmpipe finishes its drawing. "Dispatch" is the GUI thread's
longest event dispatch, the wait for the sync included. "Visible" is the time from a call to
the swap of the first frame synchronized after it.

| Phase | GUI frame interval (ms) | Sync max (ms) | Swap max (ms) | Longest dispatch (ms) |
|---|---|---|---|---|
| Startup install of the three layers (2 s, 68 frames) | max 96–98; 5–6 over 50 ms | 57–60 | 78–81 | 91–93 |
| USGS reinstalled, map idle (16,902 features, 2.0 MB; 20 runs) | max 48–112 | 38–101 | | 39–102 |
| USGS reinstalled while panning (20 runs) | max 45–56 | 39–50 | | 39–50 |
| CO-OPS or NDBC reinstalled (6 runs each) | max 16–21 | 6–10 | | 6–10 |
| Pan at zoom 11, every layer and glyph (4 s, 375–389 frames) | p50 11.0–11.4, max 13.2–14.2 | 2.5–6.0 | 5–6 | 2.7–6.2 |
| The same, glyph layers hidden (387–393 frames) | p50 10.9–11.2, max 12.5–13.8 | 2.0–2.7 | 5–7 | 2.1–2.8 |
| The same, every station layer hidden (85–87 frames) | p50 40–53, max 57–72 | 1.8–1.9 | 55–70 | 51–66 |
| Control: every source emptied, the layers shown | p50 40–51, max 63–78 | 2.0–2.1 | 61–76 | 57–72 |
| Control: the station style cleared (basemap only) | p50 40–44, max 58–59 | 1.7–1.9 | 56–57 | 52–53 |
| Every type switched off | p50 42–53, max 61–67 | 1.7–2.0 | 59–65 | 55–62 |
| A type switched off and on (toggles 2–5) | max 12–24 | under 3 | | 2–3 |
| Theme switch: the style reloads, every source re-parsed (one frame) | max 58–60 | 47–50 | 5 | 48–50 |

- **Install.** The install call itself (signals, bindings, the plugin's copy of the text)
  takes 0.1–1.5 ms; the cost is MapLibre's parse of the source in the next sync. That sync
  begins 5–6 ms after the call, so a new USGS source is visible 46–112 ms after it, and a
  CO-OPS or NDBC one 16–21 ms after.
- **USGS chunking: at the threshold, deferred to GH2.** With the map idle, 5 of the 20 USGS
  reinstalls went over 100 ms (sync up to 101 ms, visible up to 112 ms); while panning, none
  did (sync 39–50 ms). G7a builds no chunking; the owner decides after GH2 measures on real
  hardware (§11). Chunking would not shorten a theme switch, which re-adds every source in
  one sync.
- **Glyphs.** Two alternating A/B rounds: with the glyphs, p50 11.0–11.4 ms and max
  13.2–14.2 ms; without, p50 10.9–11.2 ms and max 12.5–13.8 ms. The glyph layers cost about
  0.2–0.4 ms a frame at p50 on llvmpipe.
- **Filter change.** A type switched off or on is visible 8–14 ms after the call (sync under
  3 ms). The first toggle is left out: it follows the slow-pan phase.
- **Theme switch.** One frame stalls for 48–50 ms, the re-parse of every source.
- **Transcode.** `QString::toUtf8()` of the USGS GeoJSON (1,996,745 characters, all ASCII)
  takes 0.24–0.27 ms (median of 7, in each of three runs; CO-OPS and NDBC 0.02–0.03 ms). The
  plugin offers no way to hand it UTF-8 (`SourceParameter`'s `data` is a `QString`, or a Qt
  resource path), and at this cost there is no reason to look for one: the UTF-16 copy
  stays.
- **Slow pan with no station layer drawn.** Panning drops to about 20 frames a second with
  the layers hidden, with every source empty, with every type off, and with the station
  style cleared: the basemap alone is slow, so the station code is not the cause. The time
  goes to the render thread's swap, 36–53 ms against 4 ms with the layers drawn (render-loop
  log: `swap=36` and `swap=53`); the GUI thread's `blockedForSync` of 32–49 ms is its wait
  for that swap. Why drawing the station layers makes llvmpipe's swap cheaper is
  unexplained. GH2 repeats the pan with the basemap alone on a GPU; if it is slow there,
  G7c takes it to the plugin with this bench's controls (§10).
- **Unexplained:** the startup install's longest dispatch (91–93 ms) exceeds its longest
  sync (57–60 ms), and its swap reaches 78–81 ms. And a GUI test that grabs a frame with no
  station in view can get a blank one, in the window's color, without the basemap; the
  GUI tests therefore choose views with a station in sight (`witness_for` in
  `tests/ui/test_map_layers.cpp`).

### 5.3 Spatial index and picking

**Index** (S5). `core::PointIndex` projects each point once to normalized Web Mercator
(`x` in [0, 1), `y` in [0, 1]), clamping latitude to ±85.0511°. It stores the points in
KDBush's layout: a `uint32` permutation and the points interleaved (x, y), sorted about the
median on alternating axes with `std::ranges::nth_element`, with leaves of 64 points. That
is 20 bytes per point retained, 340 KB for 17,000 (about 44 bytes per point at the peak of a
build). `core-design.md` §2.15 has the details.

```cpp
class PointIndex {
 public:
  static PointIndex build(std::span<const Location> points);  // O(n log n) expected
  static constexpr PointIndex build(std::span<const MercatorPoint> points);
  template <class F> requires std::invocable<F&, std::uint32_t>  // counts per type
  void for_each_in(const MercatorBox&, F&&) const;                // O(√n + k)
  template <class F> requires std::invocable<F&, Neighbor>       // picking
  void for_each_within(MercatorPoint, MercatorDistance, F&&) const;  // O(√n + k)
  // O(log n + t) on average, t the points at exactly the best distance
  std::optional<Neighbor> nearest_in_mercator(MercatorPoint, MercatorDistance) const;
  template <class Accept> requires std::predicate<Accept&, std::uint32_t>  // picking
  std::optional<Neighbor> nearest_in_mercator(MercatorPoint, MercatorDistance,
                                              Accept&&) const;
};
struct Neighbor { std::uint32_t index; MercatorDistance distance; };
```

Distances are measured the shorter way round in `x`, so a pick beside the antimeridian finds
markers on the other side, as the map draws them. A `MercatorBox` is `{west, width, north,
south}`; one whose `west + width` passes 1 crosses the antimeridian, and width 1 is the
whole world. `MercatorBox::of_view` builds the box a view shows (§5.4). A tolerance in
pixels becomes a distance through `view::ViewScale::distance_of` (§5.4), the scale taken
from the view. Of equally near points, `nearest_in_mercator` returns the lowest index; with
a predicate it returns the nearest point the predicate accepts, by the same branch and
bound on squared distances. `core::nearest_on_ground` is the search for pairing: a Mercator
box that bounds the circle, with a margin, then `core::distance` on the candidates
(`docs/core-design.md` §2.15).

Why a static k-d tree:
- **It works the same at every zoom.** A hash grid like the prototype's has cells fixed in
  ground size, while the pick tolerance is fixed in pixels. At zoom 4 an 8 px query spans many
  cells; at zoom 14 one cell holds far more than the query needs. A k-d tree answers a box in
  O(√n + k) at any zoom.
- **The data is static.** Catalogs change at most once per launch, project layers when a
  file is added, and a rebuild on the pool is O(n log n).
- **It is flat.** Building allocates nothing per node, and queries allocate nothing at all.

G1's benchmarks compare it with a brute-force scan at 17,000, 40,000 and 150,000 points
(`tests/core/bench_point_index.cpp`, hidden). The points are 80 % in clusters over the US
Gulf and Atlantic coasts and 20 % anywhere. A pick is `nearest_in_mercator` within 8 px; a
view count is `for_each_in` over a 1600 × 1000 px view from `MercatorBox::of_view`. Half
the query centers are 1 to 6 px from a station in a random direction, as a click is, and
half anywhere in the band. Before anything is timed, every pick and every view box is
checked against the brute force. Each batch is 1,000 queries over the same centers, so the
table is **warm throughput** (data and tree in cache), not the latency of a first query.
Release (GCC 14, `-O3`), Xeon E5-2696 v4 at 2.2 GHz, in the dev container, pinned to one
core, 2026-12-15:

```sh
cmake --build --preset release --target mov_core_geometry_tests
taskset -c 2 build/release/tests/core/mov_core_geometry_tests "[benchmark]" \
    --benchmark-samples 100 -r xml -o bench.xml
```

Each figure is the bootstrap low mean of 100 samples divided by the 1,000 queries of a
batch:

| | 17,000 | 40,000 | 150,000 |
|---|---|---|---|
| build from `Location`s (projection included) | 3.1 ms | 7.4 ms | 32.2 ms |
| build from Mercator points | 1.9 ms | 4.8 ms | 21.8 ms |
| one pick, zoom 4: index / brute force | 0.56 µs / 91 µs | 0.74 µs / 210 µs | 0.86 µs / 794 µs |
| one pick, zoom 12: index / brute force | 0.38 µs / 90 µs | 0.44 µs / 210 µs | 0.54 µs / 789 µs |
| one view count, zoom 5: index / brute force | 22 µs / 92 µs | 52 µs / 216 µs | 189 µs / 810 µs |
| one view count, zoom 10: index / brute force | 0.74 µs / 78 µs | 1.1 µs / 183 µs | 2.0 µs / 684 µs |

For every row the bootstrap interval of the mean lies within 3 % of the low mean, so the
run itself supports figures to about 3 %. The host is shared with other builds (the run
held the build lock, not the machine), so another run may differ by more.

A zoom-5 view spans about 35° of longitude and covers most of the clustered band, so it
reports a large share of all points: its time grows with n (×8.6 from 17,000 to 150,000),
as the output does, while a pick's barely moves.

**Distance** (D71). `core::distance(Location, Location) -> Length` is the haversine distance
on a sphere of the WGS 84 mean radius, 6,371,008.8 m. `core::initial_bearing` returns a
`Bearing`, or `nullopt` for the same point, its antipode, or any destination from a pole.
The CLI's `--near` used its own `distance_km` on 6,371.0 km; since G1 it uses
`core::distance` against a radius parsed as a `Length`, and its `distance_km`, `radians`
and `earth_radius_km` are gone. Distances grow by 0.00014 %. The CLI prints no
distance, so no golden changed; a station within that margin of a `--near` radius can now
fall outside it (a regression test in `tests/cli/test_network_pure.cpp` pins one).

**Pick** (S6), in `view`:

```cpp
using Selected = std::variant<StationRef, HwmRef>;
std::optional<Selected> pick(std::span<const PickLayer> layers,  // any order
                             MercatorPoint pointer, ViewScale scale, Pixels tolerance);
struct CatalogPickLayer { const StationPayload& payload; TypeSet shown; CatalogLayer layer; };
struct ProjectPickLayer { const ProjectPayload& payload; std::span<const RingPlace> rings; };
struct HwmPickLayer { const PointIndex& index; const HwmPayload& payload; };
using PickLayer = std::variant<CatalogPickLayer, ProjectPickLayer, HwmPickLayer>;
```

`ViewScale` is the view's world widths per pixel (§5.4). Pick converts pixels with it
directly and takes the style zoom for the radius table from it (`scale.zoom()`), so the
tolerance does not go through the zoom and back. A catalog layer's row of
`catalog_layer_table` gives its marker, the types it may draw and its rank; a station is in
the layer when its types meet both those types and `shown`. Every project layer has
`project_layer_rank`, before the catalog layers, and a layer of high-water marks `hwm_layer_rank`,
between the two; project layers keep their list order. A mark's radius goes by its class
(`hwm_radius`).
The map glue (G7a) builds the `PickLayer`s for each pick from the visible layers and does
not keep them: they refer to payloads it replaces on a refresh.

Each layer answers with one filtered `nearest_in_mercator` within the larger of its drawn
radius at `scale.zoom()` and `tolerance`. Then:
1. A hit is a station whose drawn disc contains the pointer (for a project square, its
   inscribed disc; for one in a nest, the outside of its own ring, §5.2). The first layer by (rank, position in `layers`) with a hit wins; within
   it, the station by (distance, position in the payload).
2. With no hit, the station by (distance, rank, position in `layers`, position in the
   payload) within `tolerance` (`pick_tolerance`, 8 px, for click and hover) wins.

The marker radius is one table in `view` (radius by style zoom, per marker kind). The map
glue generates the MapLibre `interpolate` expression from it, so drawing and picking cannot
disagree. The radii and the tolerance are provisional until GH2 tries them on real
hardware; G7b's tests click and hover overlapping markers with them. Tests
cover overlapping markers, the stacking order, ties and types not shown.

**The stations here** (decision 161): `view::markers_here(layers, what, place, scale)`
gives `what`, a station or a high-water mark, and every other one shown (a station whose ring later
layers cover too) of whose marker less
than 4 px (`here_tolerance`) shows beside its own, or the other way round: `distance < 4 px +
|radius − radius|`. That one can neither be seen nor be aimed at. It does not matter where on the
marker the pointer is. `view::parting_box` says whether zooming in parts them, and
`view::at_one_place` which stations share a place on the ground: within 100 m, or a CO-OPS gauge and
NDBC's record of it within 3 km. Why there are three rules of "the same place" is told once, in
`mov/view/same_place.hpp`.

### 5.4 Camera and zoom

`MapCamera` holds the current `ViewBox`, which QML sets on every change of `center`,
`zoomLevel`, `width` or `height`. The `MercatorBox` for the in-view counts comes from
`MercatorBox::of_view`: the center plus and minus half the view's Mercator width and
height, never the corners' wrapped coordinates, which cannot tell a view across the
antimeridian from one that is not, nor a view wider than the world from a narrow one (a
view one world wide or wider is the whole world):

```qml
mapCamera.setView({northWest: c(0, 0), southEast: c(width, height), widthPx: width, heightPx: height})
```

Here `c(x, y)` is `map.toCoordinate(Qt.point(x, y))` as a `GeoPoint`. `view::camera_view`
turns the corners into that view: its height from their Mercator y, its width the eastward
span from the west corner to the east one plus the whole worlds that bring it nearest to
`height · widthPx / heightPx` (square pixels), so the wrapped corners only fix the view's
place within a world. A box with no pixels or a north below its south is ignored.

**Style zoom.** C++ derives the style zoom from the view rather than trusting a tile
convention. MapLibre's zoom counts 512-px tiles, while Qt Location's `zoomLevel` follows its
own convention. With bearing and tilt at 0:

  `style_zoom = log2(widthPx / (512 · Δx_mercator))`

where Δx_mercator is the view's width in normalized Mercator units. Picking (§5.3) and the
radius expression (`["zoom"]`) use the same value. The pick tolerance in world widths is
`view::ViewScale::distance_of(8 px)`, the scale `Δx_mercator / widthPx` straight from the
view rather than through `style_zoom` and back. It is the one conversion from pixels to
Mercator distances, and it is total: a product past the largest double is the largest
distance.

`settled()` is emitted 150 ms after the last change (`TimerSource`): a debounce, so a pan
emits once, when it ends. `settled_view()` is then the view; AppState passes its box to
`StationLayers::set_count_box`. The in-view counts per type (`for_each_in`) are recomputed
only then, for a new layer (that provider's only) and for new shown types, and a row emits
only if its count changed. `Main.qml` reports the view once the map is ready as well as on
every change, so the first frame has a view (and counts) without a pan.

### 5.5 Selection, hover, labels, sprites

- **Hover.** A `HoverHandler` calls `mapPointer.hoverAt(point)` on every move. A pick costs
  microseconds (§2.2). A hit sets the pointing-hand cursor and the hover source.
- **Selection.** The selection source and the hover source each hold one feature, and each
  has a ring layer.
- **Labels.** The names of the selected and hovered stations are QML items (`MapQuickItem`),
  at most two of them. The station layers therefore never depend on the basemap's glyph
  server.
- **Fly-to.** A search, favorite or recent selection flies to the station over 300 ms:
  `CoordinateAnimation` on `center`, and zoom to at least 9. The station lands in the middle of
  the free map beside Details, and a clicked station is panned out from under the card
  (`docs/chart-design.md` §7.1).
- **As built (G7b).**
  - `app::MapPointer` (`tapAt`, `hoverAt`, `hoverExited`, `hovered()`, `overStation`) places
    the pointer with `view::mercator_at` (the camera's current view; x wrapped, nothing
    beyond a pole) and picks among the installed catalog layers and the shown types. A tap
    selects in place; hovering never selects. `MapPointerArea.qml` lies over the map with a
    `TapHandler` (left button; a drag pans and is no tap) and a `HoverHandler` (the pointing
    hand while `overStation`).
  - `app::MapMarks` gives QML the selected and hovered stations as `stationMark` values
    (`shown`, `at`, `name`, the ring's one-feature `geojson`), recomputed on a selection, a
    hover and every catalog install. A station in no installed catalog has no mark. The
    hovered mark is not shown while it is the selected station, so a station has one label.
    Since P13 the hovered one is `app::Hover`'s, which has it from `MapPointer` or from the
    scatter plot of high-water marks: what the last of the two to point at something points
    at, and once it points at nothing, what the other does.
  - The hover is picked again at the pointer's last position when the map settles, the
    shown types change or a catalog is installed, so it never stays on a marker no longer
    under the pointer. The selection survives a type filter: its ring and label stay when
    its type is hidden.
  - The shell's cards take the pointer: a click or hover on a panel over a marker never
    reaches `MapPointer` (the handlers' grab is passive; `test_map_pointer_area.cpp`).
  - **Rings:** `StationStyle::ringPaint` (glue): a gauge's radius plus 2 px at each radius
    stop, so the ring clears every catalog marker; 2 px for hover in `Tokens.hoverRing`, 3 px
    for the selection in `Tokens.selectionRing`. The two ring layers sit above every station
    layer in `StationMapStyle.qml`, the selection's on top. On a compared station both start
    outside that station's own ring (`docs/chart-design.md` §7.3). About a high-water mark both
    start at the disc of its class (`docs/phase6-design.md` §4.5).
  - **Labels:** `MapStationLabel.qml`, a `MapQuickItem` (`parent: mapView.map`) holding the
    mockup's pill (A2): `surfaceSolid`, `outline` border, `labelSize` semibold, its left edge
    24 px right of the station.
  - **Fly-to:** `Selection::select(ref, Reveal::fly_to)` emits `revealRequested()`, even for
    the station already selected; `MapMarks::flyRequested(to)` reaches `StationMap.qml`, which
    animates `zoomLevel` and `center` together over `Tokens.durationLong` (300 ms,
    `InOutQuad`), the center from `MapCamera::centerFor`. A tap on a station
    (`MapPointer::stationTapped`) moves the map only when Details or the controls beside it
    cover the station (`MapCamera::nearestCenterFor`). "Zoom 9" is read as the style zoom where the
    glyphs start (D99): `StationStyle.glyphMinZoomLevel`, Qt Location's `zoomLevel` 10
    (`zoom_level_of`). A station of an installed catalog is flown to at once. A catalog station whose
    provider has no layer yet (a recent chosen during the startup) waits: that provider's
    first install flies to it if the layer has it, and ends the wait either way; another
    selection ends it too (G11, `MapMarks::on_installed`). A station an installed layer
    lacks (a dimmed favorite) is selected in place and does not wait, so a later refresh
    never moves the map from where the user took it. A project station is selected in
    place. Search, favorites and recents (G11) are its first
    callers.
- **Clearing.** A tap on empty map clears the selection (decision 145), as Esc and the panel's
  close button do: Details closes, the focus goes where Close sends it (`FocusReturn`), and a
  running fetch is cancelled (`SelectionFetch` hears `Selection::changed`). Map is empty where the
  pick (§5.3) hits nothing; a ring, a label and a project station are hits. A drag or a pan is no
  tap. A Shift tap on empty map does nothing, and Compare mode stays open.

  A press outside an open popover or menu closes the popup, and on empty map does nothing more. On
  a station that tap still selects the station. `MapPointerArea` hears the press from the window's
  overlay before the popup closes, and asks `OpenPopups`: each `Popover`, `Menu` and `PickerField`
  list counts itself there while it shows (a tooltip does not). The area then passes
  `MapPointer::Press::ClosedPopup` to `tapAt`.
- **Stations on top of each other** (decision 161).
  - **Taps** (`MapPointer::tapAt`). A tap selects the topmost station. When the selected station is
    already one of those here (§5.3), and there are two or more, the tap shows them and the
    selection stays. With Shift it does so once one of them is compared. A tap whose press has just
    closed them does nothing more (`Press::ClosedStations`), and the second tap of a double click
    never opens them. A tap on a compared station's letter means that station and never shows them.
  - **The label** of the selected station says how many others are here: "+2". It is then a button
    that shows them, a Tab stop after the map. The label goes left of the marker where Details or
    the window's edge would cut it. A station on the selected one has no label of its own on hover.
  - `app::StationsHere` holds the open stations. It closes when the map moves, the selection
    changes, or other stations are drawn there. `StationsHereView.qml` shows it.
  - **The list** (`StationChoiceList.qml`): a popover under the label, or above it where there is more
    room, of at most 8 rows; more scroll. A row selects its station in place; with Shift it adds the
    station to the comparison or takes it out, and the list stays open. The last row zooms in, where
    that parts the stations.
  - The selected station's own marker is drawn over the others here, by layers that repeat the
    catalogs' over the selection's source (`selected-…`).
- **Sprites** (`mov/ui/map/sprite_file.hpp`: `render_glyph`, `store_sprite`; the QML element
  `GlyphSprite`) for provider glyphs, project squares and, in Phase 6, HWM classes:
  - drawn on the GUI thread with `QPainter` into a `QImage` at the window's device pixel
    ratio;
  - encoded to PNG and written on the pool to `CacheLocation/map/sprites/` under a
    content-addressed name `<name>-<dpr>-<theme>-<hash>.png`, written to a temporary file and
    renamed;
  - the path is given to `ImageParameter` from the GUI continuation;
  - drawn at `icon-size` 1/DPR, because `addImage` takes no pixel ratio (§2.1).

  A change of pixel ratio or theme renders a new set of files. An existing file of the same
  name is reused. The style's image names are not the files': an image whose colors follow the
  theme has a name for each theme (the rule and its reason are at `GlyphSprite`).

  As built (G7a): free functions and `GlyphSprite`; there is no state shared between sprites. One
  `GlyphSprite` per provider
  glyph (`glyphSprite` in `StationMapStyle.qml`), its inputs bound to `Tokens`, `Icons`
  and `DevicePixels.ratioOf`. A change of inputs draws once per event-loop turn; the
  write's answer comes back through `then(this, ...)` (§3.4). Every drawing makes the
  answers to older ones stale, even one whose inputs cannot be drawn, so `path` only moves
  to the latest inputs' sprite. `pathDevicePixelRatio` is the ratio the sprite at `path`
  was drawn at, and the glyph layer's `icon-size` divides by it, so the size never runs
  ahead of the image after a ratio change. Before the first sprite the ratio is 0 and the glyph
  layer is hidden, because MapLibre lays a tile's symbols out without an image that it does not have
  yet, and does not lay them out again when the image comes. With a `discColor`, the glyph is drawn
  on an outlined disc: the compared stations' letters. The hash is the first 16 hexadecimal digits
  of SHA-256 over the image's size, ratio and pixels, as premultiplied ARGB32. A file of the name is
  reused once it decodes to an image of the right size (a damaged one is written again); the name is
  trusted for the pixels. A rename that fails while a valid file of the name is there (another
  writer) counts as written. After a store the other files of the same `<name>-<dpr>-<theme>` stem
  and their stray temporaries are deleted; files of other themes and ratios stay for a switch back.
  The plugin reads each file on the GUI thread (§3.4).

### 5.6 Controls and keyboard

- **Bearing and tilt stay 0** (`maximumTilt: 0`, no rotation), so there is no compass.
- **Controls** are a row at the bottom left, from left to right: the map's style (the basemap
  picker), reset view, zoom in, zoom out. They never move, hide or lie under anything, whatever is
  open (decision 163); the drawer ends above them.
  - The attribution sits at the bottom right, and the scale bar to its left. The bar's length comes
    from two `toCoordinate` points and `distanceTo`, rounded to 1, 2 or 5 × 10ⁿ in km, or in mi for
    English units.
- **Keyboard.** The map takes focus: the arrows pan by a quarter of the view, + and − zoom,
  and Home resets the view.
- **Accessibility.** The map's role is `Graphic`, its name "Map", and its description gives
  the counts in view and the selection. Every map action also has a keyboard path through
  search and the panels.
- **As built (G7c).**
  - **Controls.** `MapControls.qml`, in `Main.qml` over the shell: one card, `space4` from the
    window's left and bottom, `Tokens.mapControlsHeight` (`controlHeight` + 2 × `space1` = 42 px)
    high: the picker, a divider, Reset view (`recenter`), Zoom in and Zoom out. In the Tab order they
    follow the shell's toasts. The picker's button is a folded map, "Map style", as
    Settings › Map calls the same choice; a layers glyph would read as data layers, and
    "Basemap" is a word of the trade. A zoom button is disabled at the map's zoom limit.
  - **The style menu** (`MapStyleMenu.qml`) opens above the card, over the open drawer, in line with
    its left edge: "Follow the theme", then `MapSettings.basemapNames`, with a separator before
    each service's (`serviceRows`), checking `chosenIndex` (−1 follows the theme) and choosing
    through `chooseIndex`; under Satellite, its "Labels" (§5.1). All its rows show in the least
    window.
  - **It stays open on a pick (D162),** alone among the app's menus: the map changes behind it, the
    check mark moves, and one can try one style after the other. A press outside it, Esc and its
    button close it. With the keys, Enter and Space pick and the focus stays on the row; Down goes
    from Satellite to "Labels", enabled by the pick, not by its tiles. Qt's `Menu` closes on any
    `MenuItem` triggered, so the rows are none: radio buttons and a check box, drawn as the other
    menus' rows are. Qt's arrow keys go through them, from the row that has the focus.
  - **Scale bar.** `view::scale_bar` (`scale_bar.hpp`) takes the ground distance across the
    bar's room (144 px) and the units. Below 1 km (1 mi) it reads in m (ft), not in
    fractions of a km, and it shows no bar below 1 m (1 ft). `app::MapScale` keeps the
    last measure and follows `Query`'s units. `Main.qml` measures on every view change
    and when the bar moves (a resized window, another attribution): `toCoordinate` at both
    ends of the room, on the bar's row, then `distanceTo`, or NaN when an end is off the map. `ScaleBar.qml` draws the bar
    right-aligned on the attribution's backdrop, with the distance above it.
  - **Keys** are handled on the `MapView`. Tab gives it the focus (`focusPolicy:
    Qt.TabFocus`), and so does a press on it, through a passive `PointHandler` (an Item's
    click focus never comes: the map's handlers take the press; a press on a control over
    the map leaves the focus there). The arrows call `Map.pan` by a quarter of the view,
    +, = and − zoom by one level within the map's range, and Home flies home. A key with
    Ctrl, Alt or Meta passes on to the shortcuts. Reset and fly-to share one animation
    (`flyTo`, `durationLong`). Focus from the keyboard (Tab, a toast handing it back;
    not a press) shows a `FocusRing` just inside the map's edge (an Item has no
    `focusReason`: `pressFocused` marks a press's focus). The Keyboard shortcuts dialog lists
    the map's keys under "On the map" (`ShortcutsDialog.mapKeys`, kept in step with
    `mapKey` by hand: they are not commands), and those of the chart and its table
    likewise (`chartKeys`, `tableKeys`).
  - **Camera.** `MapCamera` takes `setPosition(center, zoomLevel)` with each view report;
    a new position restarts the settle, as a new view does, and the position is stored
    in `state/camera` when the view settles, and by the camera's destructor for a move
    just before quit. The map opens at
    `startCenter`/`startZoomLevel`, the stored position, and Reset goes to
    `homeCenter`/`homeZoomLevel` (`view::home_camera`). `view::CameraPosition` rounds to
    1e-6° and 1e-4 zoom, so the map's reading of the place it was given is the same
    value and an untouched file is not rewritten. The file holds `lat,lon,zoom level`,
    each value as its shortest decimal.
  - **Accessibility.** The map's description is `MapMarks.mapDescription`, from
    `view::map_description`: "1 station in view", "N stations in view", then ". Selected:
    name"; a part that is unknown is left out. The count is
    `StationLayers::drawn_in_view`, the sum of the providers' `drawn` counts, nullopt
    until one is known. The plural is spelled out in C++: `qsTr`'s `%n` plural needs a
    loaded translation, and the app ships none.
  - **Toasts** stand above the controls' row and clear of the open style menu, or beside Details
    (`docs/chart-design.md` §7.1).

---

## 6. Design system

### 6.1 Tokens

`Tokens` is a QML singleton in `MetOceanViewer.Design`. Every color, size, radius, shadow and
duration comes from it; controls hard-code none.

A QML singleton cannot take required properties. `Tokens` therefore exposes two plain inputs,
`dark`, which `Main.qml` binds once from `appState.appearance`, and `frosted`, unbound
until G8. Each harness test builds a fresh engine, so a test cannot leak these inputs into
the next.

| Group | Tokens (initial values from the approved mockup, refined by the contrast test) |
|---|---|
| Surfaces | `surface` (translucent when frosted), `surfaceSolid`, `surfaceSunken`, `surfaceHover`, `surfaceSelected`, `scrim` |
| Lines | `outline`, `outlineStrong`, `divider` |
| Text | `textPrimary`, `textSecondary`, `textTertiary`, `textOnAccent` |
| Accent and state | `accent`, `accentSoft`, `focusRing`, `positive`, `warning`, `danger` and their `…Soft` fills |
| Providers | `coops`, `usgs`, `ndbc` |
| Series and chart | `observed`, `predicted`, `residual`, `seriesColors`, `compareSlots`, `gridLine`, `axisLine`; `palette(dark, highContrast)` gives them for either theme; sizes in `docs/chart-design.md` §7.5 |
| Projects | `projectPalette`, 8 colors; `view` assigns the slots in order (D56) |
| HWM (Phase 6) | `hwmClasses`, 8 colors from blue through gray to red, one per class of `core::ErrorClasses` (7 breaks, D54); `hwmEdge`, round each disc's outline; `hwmDry`, the ring of a dry mark |
| Map | `markerStroke`, `selectionRing`, `hoverRing`; `mapPalette(dark)` (`MapPalette.qml`) gives them, the providers' colors, `projectPalette` and the HWM colors for either theme |
| Type (Inter) | sizes: overline 10 (upper case, tracked), caption 11, label 12, body 13, title 17, headline 22; weights 400, 500 and 600; numbers use `font.features: {"tnum": 1}` |
| Spacing | 4, 8, 12, 16, 20, 24; radii 6, 10, 16; control height 34 |
| Elevation | `elevationCard`, `elevationMenu` (menus, dialogs) |
| Motion | 120, 200 and 300 ms with `OutCubic` easing, 800 with `InOutQuad` for a chart's new lines, all 0 without `Tokens.motion` (§6.7) |

**Contrast test** (G3a), computing WCAG ratios from the loaded tokens in both themes:
- Text roles against the surfaces they sit on: at least 4.5:1. `textTertiary` needs only
  3:1, and is used for non-essential text only.
- The focus ring against surfaces and against both basemaps' land and water colors: at least
  3:1.
- Markers against both basemaps: at least 3:1. Of a high-water mark the edge, where its class's color
  has less.
- The two ends of `hwmClasses` against each network's color: at least 10 in OKLab (times 100), for the
  usual sight and for red-green color blindness.
- Line colors against the card, in high contrast too: at least 3:1.

As built (G3a; `src/ui/qml/design/Tokens.qml`, `tests/ui/test_tokens.cpp`):
- **Names.** The type scale is `overlineSize`, `captionSize`, `labelSize`, `bodySize`,
  `titleSize` and `headlineSize`, with `overlineTracking`, `weightRegular`, `weightMedium`
  and `weightSemiBold`. Spacing is `space1` to `space6` (4 to 24), radii `radiusSmall`,
  `radiusMedium` and `radiusLarge`, then `controlHeight`, `focusRingWidth` (2) and `iconSize`
  (20). Motion is `durationShort`, `durationMedium`, `durationLong` and
  `easing`, `durationDraw` and `easingDraw`, and the input `motion` (§6.7). Each
  elevation is an `Elevation` object (`blur`, `verticalOffset`, `color`) in RectangularShadow's
  terms. `frostOpacity` is the frosted `surface`'s opacity, and `mapOverlayOpacity` that of
  the labels laid on the map (`imageryOverlayOpacity` over satellite imagery, §5.2).
- **Values** are the approved mockup's (style A, revision A2), in both themes. An A2 color
  that fails the contrast test has its OKLab lightness adjusted until the test passes
  (accepted by the owner, decision 96):

  | Theme | Token | A2 | Now | Worst pairing | Ratio A2 → now |
  |---|---|---|---|---|---|
  | light | `textTertiary` | `#8a93a3` | `#808898` | on `surfaceHover` | 2.61 → 3.01 |
  | light | `focusRing` (A2: `accent`) | `#1f6feb` | `#1668e3` | on `positron` water | 2.74 → 3.01 |
  | light | `coops` | `#257de0` | `#0d6dcf` | on `positron` water | 2.44 → 3.02 |
  | light | `usgs` | `#00b894` | `#007d5d` | on `positron` water | 1.50 → 3.03 |
  | light | `ndbc` | `#f47230` | `#c24400` | on `positron` water | 1.70 → 3.01 |
  | light | `predicted` | `#98a1b0` | `#8c95a4` | on `surfaceSolid` | 2.61 → 3.02 |
  | light | `seriesColors[5]` (amber) | `#d99400` | `#cb8600` | on `surfaceSolid` | 2.57 → 3.02 |
  | dark | `textSecondary` | `#9aa3b2` | `#9ba4b3` | on `surfaceSelected` | 4.49 → 4.55 |
  | dark | `textTertiary` | `#6f7888` | `#7a8494` | on `surfaceSelected` | 2.57 → 3.02 |
  | dark | `accent` | `#4c9aff` | `#2676d8` | `textOnAccent` (`#ffffff`) on it | 2.85 → 4.50 |

  Not in A2: `residual`, `hoverRing`, the durations, `projectPalette` indexes 3 to 7
  (0 to 2 are A2's ADCIRC, D-Flow FM and tides colors), `hwmClasses` (A2's five-stop ramp
  sampled at eight points in OKLab, its ends changed since: `docs/phase6-design.md` §4.1) and `elevationMenu` (twice the card's offset, blur
  capped at 1.0).
- **What the test checks.** Text on the solid surfaces (`surfaceSolid`,
  `surfaceSunken`, `surfaceHover`, `surfaceSelected`), plus `textOnAccent` on `accent`
  at 4.5:1. The frosted `surface` sits over the blurred map, which no fixed color stands
  for, so it is not checked. "Both basemaps" means each theme against the basemap it
  shows by default (D61): light against `positron`, dark against `dark`. A user who picks
  the other basemap gets no contrast guarantee, but for the satellite styles (§5.2). The land and
  water colors are the
  styles' `background` and `water` fills, copied into the test with the date they were
  read. Markers are `coops`, `usgs` and `ndbc`, plus `selectionRing` and `hoverRing`.
- **Pinned beside it.** `projectPalette` has `view::PaletteSlot::count` colors and
  `hwmClasses` one per class of `core::ErrorClasses`. `bodySize` equals
  `ui::body_font_pixel_size`. The inputs start false in every engine.

### 6.2 Color scheme

`view::resolve_dark(ThemePreference, SystemScheme) -> bool` decides whether the theme is
dark. `ThemePreference` (`system`, `light`, `dark`) is the `appearance/theme` setting;
`SystemScheme` is the platform's hint, never a setting:
- `Light` and `Dark` are what they say.
- `System` follows the system hint, and treats `Unknown` as light (§2.2: `Unknown` is
  common).

`Appearance` calls it with the preference and the current `styleHints.colorScheme`, and
updates on `colorSchemeChanged`. The answer is never read back from `styleHints`.

From G8 on, `ui` also passes the preference to `styleHints.colorScheme`, for native dialogs and
title bars only. That write is a request, and `System` writes `Unknown`. The basemap follows
`dark` (D61).

As built (G3a):
- **`app::Appearance`** keeps the last value it announced, refreshed on every
  `SettingsStore::changed`, so a change made through the store (the Settings dialog)
  reaches it too. `setTheme` writes to the store.
  QML sees `theme` (the enum `Appearance.System`, `.Light`, `.Dark`, which mirrors
  `view::ThemePreference`) and `dark`.
- **The platform's scheme.** `app` cannot read `QStyleHints` (Qt Gui), so
  `ui::follow_system_color_scheme(hints, appearance)` passes the scheme now and on every
  `colorSchemeChanged`. `CompositionRoot` calls it. The scheme is never stored.
- **Not built yet.** The write-back to `styleHints.colorScheme` (G8) goes in the same unit
  (`ui/color_scheme`), so that one object both reads and writes the hints. Once the app
  writes the scheme, `colorScheme` reports the app's own request, not the platform's, and
  `Appearance::set_system_scheme` takes only the platform's answer. G8 must therefore stop
  passing the scheme while the preference is Light or Dark, and read it again after
  writing `Unknown`.

### 6.3 Icons

Material Symbols Rounded are addressed by codepoint (S11): `Icons.search` is `"\uef7a"`.
- The generated `Icons.qml` lists only the icons the app uses, so qmllint rejects an unknown
  name. The list is `src/ui/qml/design/icons.txt`; `Icons.fontFamily` is the font's family.
- The `Icon` control sets the family, `font.variableAxes` (`FILL` 1 for the current rail tab,
  `wght`, `opsz`, `GRAD`) and a color role.
- An icon is `Accessible.ignored`. The button around it carries the name.
- As built (G3a): `Icon { glyph: Icons.search }`, with `filled`, `weight` (`wght`), `grade`
  (`GRAD`) and `size` (pixels, default `Tokens.iconSize`). The optical size (`opsz`)
  follows `size`, clamped to the font's 20 to 48. The color defaults to
  `Tokens.textSecondary`.

### 6.4 House controls

The house controls are built on Qt Quick Templates (`import QtQuick.Templates as T`, D80),
styled only from `Tokens`, and live in `src/ui/qml/design/`. Basic is the fallback style for
controls not restyled.

| Group | Control | Base | Role |
|---|---|---|---|
| simple (G4a) | `FocusRing` | `Item` | ignored |
| | `TextLabel`, `NumberLabel` | `Text` with `PlainText` | `StaticText` |
| | `Button` (primary, secondary, danger, quiet) | `T.Button` | `Button` |
| | `IconButton` | `T.AbstractButton` | `Button`, named from its tooltip |
| | `Toggle` | `T.Switch` | `Switch` |
| | `CheckBox` | `T.CheckBox` | `CheckBox` |
| | `TextField`, `SearchField` | `T.TextField` | `EditableText` |
| | `Chip` | `T.AbstractButton` | `CheckBox` or `Button` |
| | `ToolTip` | `T.ToolTip` | `ToolTip` |
| | `Card` (solid) | `T.Pane` | `Pane` |
| | `ProgressBar` (determinate, indeterminate; G13) | `T.ProgressBar` | `ProgressBar` |
| | `ScrollMark`, attached to a `Flickable` or beside it | `T.ScrollIndicator` | none |
| | `DashedOutline`: the outline of a place that takes a drop | `Shape` | ignored |
| | `FocusScroller`: a column of controls that scrolls to the one the keyboard is on, with room for its ring | `Flickable` | none |
| composite (G4b) | `SegmentedControl` | `ChoiceBar` (`T.TabBar`) of `ChoiceButton`s (`T.TabButton`) | `Grouping` of `RadioButton` |
| | `Rail`, `RailTab` | `ChoiceBar` (`T.TabBar`), `ChoiceButton` (`T.TabButton`) | `PageTabList`, `PageTab` |
| | `ChoiceList`, `ChoiceRow` | `FocusScope`, `T.AbstractButton` | `Grouping` of `RadioButton` |
| | `PickerField` | `T.ComboBox` | `ComboBox` |
| | `FieldButton`, `MenuField` (G18) | `T.AbstractButton`, `FieldButton` | `ComboBox`; a list of `ListItem`s |
| | `DateField` (G18) | `TextField` | `EditableText` |
| | `CalendarField`: a `DateField` with a button that opens a calendar | `DateField` | `EditableText` with a `Button` |
| | `MonthCalendar` (G18) | `T.Control` | `Table` of `Button`s |
| | `Menu`, `MenuRow`, `MenuSeparator` | `T.Menu`, `T.MenuItem`, `T.MenuSeparator` | `PopupMenu`, `MenuItem`, `Separator` |
| | `SwatchMenu` (P4 of `phase6-design.md`) | `T.Menu`, `T.MenuItem` | `PopupMenu`, `RadioButton` |
| overlay (G4c) | `DialogFrame`, `ModalHost` | `T.Dialog` (`Popup.Item`) | `Dialog` |
| | `Toast` | `T.Control` | `AlertMessage` |
| | `Popover` (G18) | `T.Popup` (`Popup.Item`) | none; its content has its own |

**Which date field.** `DateField` where a calendar stands beside it (the Range popover);
it has no picture of a calendar, which would look like a button. A time of day alone is a `TextField` without a picture: beside a
`CalendarField` a clock would look like a button too. `CalendarField` for a date alone: at its end
is a button, a tab stop after the text, that opens a `MonthCalendar` in a `Popover` under the field,
or over it where there is more room. The calendar opens at the date in the field, marked, or at today's
month when there is none, with the focus on its days. A day chosen, Escape and a press elsewhere
close it, and the focus goes back to the button, unless the press gave it to another control. The
control knows no text of a date: whoever uses it gives the day (`toggleCalendar`) and writes the one
chosen (`picked`).

`MonthCalendar` turns by a month and by a year. Its buttons go on while they are held down, and
Shift with Page Up and Page Down is a year, since a model run can be decades back.

**Which list.** `PickerField` for a short flat list (a setting's values); `MenuField` for one
with groups, details or a filter (the Details bar), over a model with `MenuListModel`'s roles
and properties; `Menu` for commands. A popup of any other content is a `Popover`: `MenuField`'s
list and the Range popover are ones. Each of these counts itself in the singleton `OpenPopups`
while it shows (the internal `PopupCount`), so the map can tell a press that closed one
(§5.5, Clearing).

Every control passes this checklist, each item tested:
1. It is built on Templates.
2. Tab reaches it in reading order, and a composite is one tab stop.
3. Space and Enter activate it, arrows move inside a composite, and Escape closes and returns
   focus.
4. The 2 px ring in `Tokens.focusRing` is bound to `visualFocus`, so it shows on keyboard
   focus only.
5. Focus moves before the tab stop changes.
6. `Accessible.role` is set.
7. `Accessible.name` is set.
8. Its state (checked, expanded, selected) is exposed.
9. Decoration is `Accessible.ignored`.
10. Toasts and fetch results are announced.
11. Targets are at least 24 × 24 px, and contrast meets §6.1.
12. Outlines are thicker when `contrastPreference` is `HighContrast`.

As built (G4a; `src/ui/qml/design/`, tests `tests/ui/test_<control>.cpp`):
- **Surfaces stop the pointer (G13a).** `RaisedSurface`, the background of every surface
  laid over the map (`Card`, `Toast`, `ModalHost` and so the dialogs, `Menu`,
  `PickerField`'s list), holds a `MouseArea` behind the controls that takes a press
  (keeping it) and the wheel. That alone did not stop a drag: the control a surface
  backs (a Pane, a Popup) takes a press on its empty part without keeping it, Qt still
  offers the press to the handlers below, and MapView's `DragHandler`s, allowed by
  default to take a drag over from an item, panned the map under a dragged dialog.
  They were also allowed to take a drag over from a handler of another type. Qt counts two
  `DragHandler`s as of different types where QML gave either a property or a signal, so the map took
  each drag of the chart. `StationMap.qml` therefore takes all of `CanTakeOverFromAnything` out of
  their `grabPermissions`: the map pans only from a press that nothing else holds. (A `DragHandler`
  in the surface, tried first, broke the clicks of the controls on it.) A touchpad's pinch is no
  press: Qt offers it to every `PinchHandler` under the pointer until an item accepts it. So the
  surface, and the scrim behind a dialog, hold a `PinchStop` (C++), which accepts it. Tests:
  `tests/ui/test_map_keys.cpp`, "A drag, a wheel or a pinch on an overlay leaves the
  map's camera" and "The pointer on a chart leaves the map's camera".
- **Shared pieces.** Each control's ring is a `FocusRing` in its background, or around its
  indicator, with `visible` bound to `visualFocus`. `TextField` has no `visualFocus` of
  its own, so it declares one from `focusReason` (Tab, Backtab, shortcut). The hover and
  press feedback of `Button`, `IconButton` and `Chip`, and of the chart's zoom pill, is
  `StateLayer`: the foreground color over the fill at `hoverOpacity` or `pressedOpacity`. Labels,
  icons and placeholders inside a control are `Accessible.ignored`; the control carries the
  name. A disabled control is drawn at `disabledOpacity`. Return and the keypad's Enter
  call `click()`, since Qt's buttons take only Space.
- **A held key presses once** (`Button`, `IconButton`; D152). A press can put the focus on another
  button, which the repeats would press: an Enter held on "Remove all" would go on to its Undo.
  Return and Enter act on the first press only. Space acts on its release, and X11 and Wayland tell
  a repeat as a release and a press, so the repeats of Space are left out too
  (`tests/ui/held_key.hpp`).
- **API.** `Button { variant: Button.Primary; glyph: Icons.add; text: … }`, its
  variants an enum, `Secondary` by default. `IconButton` requires `glyph` and `text`; the
  text is drawn only as its `ToolTip`, shown on hover and on keyboard focus. A checkable
  `IconButton` with `fillsWhenChecked` shows its state in the glyph instead of a tint:
  checked, the icon filled in `filledColor` (the favorite stars: `Tokens.warning`; every eye
  that shows or hides something: `textAccent`); unchecked, the outline in the normal icon
  color. An `IconButton` with an `unavailableReason` is off as a `FieldButton` is: it keeps its tab
  stop and the focus, and says the reason; `requested` is its press while it is on. `Toggle` and
  `CheckBox` without text need an `Accessible.name`. A `TextField` is named by its
  placeholder unless it sets `Accessible.name`; `invalid` gives it an outline in the danger
  color and `errorText` as its description. `SearchField` adds the search icon, a key
  cap from `shortcutHint` shown while unfocused, and Escape: it clears the text, or on an
  empty field passes the key on. A `Chip` is a `CheckBox` to screen readers when
  checkable. `ToolTip` is declared by its control, never the attached `ToolTip.text`,
  which would make a Basic tooltip; a tooltip never has the focus, so its control closes
  it on Escape (`IconButton` sets its tooltip's `visible` on hover and focus changes
  rather than binding it, so that the close sticks). This leaves G4c no Basic tooltip
  to replace.
- **Roles Qt gets wrong for us.** Qt gives a `T.Switch` the `CheckBox` role and a
  checkable button the `CheckBox` role; `Toggle` sets `Switch` and `IconButton` `Button`
  (a checked one is a pressed button). Qt does not report a partially checked
  `T.CheckBox` as mixed; `CheckBox` sets `Accessible.checkStateMixed`.
- **Shared internals.** `IndicatorLabel` (the text beside a check box's or a switch's
  indicator) is `QT_QML_INTERNAL_TYPE`. The controls' tests share
  `tests/ui/control_checklist.hpp`: Tab order and ring, Space and Enter, the disabled
  state, outlines in high contrast, hover and press. `QuickHarness` sends hover, press
  and release for the last.
- **Not tested.** The binding of `Tokens.highContrast` in `Main.qml`: Qt has no setter
  for the platform's contrast preference, so the tests set the token input directly.
- **`Card`** is a `T.Pane`, not an `Item`: it keeps clicks from the map under it, sizes
  itself from one child's implicit size plus `padding`, and is a `Pane` to screen readers
  already. The shadow is a `RectangularShadow` under the face: no texture, so nothing is
  blurred again while a surface changes its size (§6.7). Once G8 makes the face translucent, G8
  must keep it from showing through.
- **Tokens added**: the input `highContrast` (bound in `Main.qml` to
  `Application.styleHints.accessibility.contrastPreference`), which makes `outlineWidth`
  2 instead of 1 and `focusRingWidth` 3 instead of 2; `textAccent`; `outlineControl`
  (D97); `chipHeight`,
  `checkBoxSize`, `checkMarkSize`, the switch's `switchTrackWidth`, `switchTrackHeight`,
  `switchKnobSize` and `switchKnob`; `hoverOpacity`, `pressedOpacity`, `disabledOpacity`;
  `shadowReach`; `toolTipDelay`.
- **Values** are A2's (`PrimaryButton`, `IconButton`, `Toggle`, `CheckBox_`, `Field`,
  `SeriesChip`, `Card`, the search field of `TopBar`), apart from these:

  | What | A2 | Now | Why |
  |---|---|---|---|
  | Secondary button label, checked icon | `accent` | `textAccent` (light `#1567e3`, dark `#4c9aff`) | `accent` on `accentSoft` is 4.06:1 (light) and 2.89:1 (dark); `textAccent` passes 4.5:1, its OKLab lightness moved from `accent` (light) and A2's dark `accent` |
  | Button, icon button and field height | 36 | `controlHeight` (34) | one height for every control |
  | Gaps, paddings of 6, 10 and 14 px | 6, 10, 14 | `space2` (8), `space3` (12) | the 4/8 grid |
  | Check box corner | 5 | `radiusSmall` (6) | the radius scale |
  | Button icon | 18 px | `iconSize` (20) | one icon size |
  | Placeholder text | `textTertiary` | `textSecondary` | a placeholder is text a user needs (4.5:1) |
  | Unchecked chip label | `textTertiary` | `textSecondary` | the same |
  | Hover, press, disabled | not in A2 | state layer, `disabledOpacity` | |
  | Tooltip | not in A2 | `surfaceSolid`, `outlineStrong` border, label size | |
  | Unchecked box, off switch, unselected chip outline | `outlineStrong` (about 1.3:1 on the card) | `outlineControl` (light `#8c8d90`, dark `#6e7177`) | D97: 3:1 against `surfaceSolid` and `surfaceSunken`, its OKLab lightness moved from `outlineStrong` over the card |

  The contrast test checks the new pairs (`textAccent` and `danger` on their tints over
  `surfaceSolid`, `accent` as a control's shape at 3:1, and `outlineControl` at 3:1 on
  `surfaceSolid` and `surfaceSunken`, in high contrast too: D97). Dividers, card borders,
  the field's outline and the tooltip's border keep `outlineStrong` or `outline`.

As built (G4b; the composite group):
- **Choice groups.** `SegmentedControl` and `Rail` derive from `ChoiceBar`, and a segment
  and `RailTab` from `ChoiceButton`, both internal. `ChoiceBar` is a `T.TabBar` for its
  mechanics only: Qt keeps `currentIndex` and the checked button in step in C++, so a
  binding on `currentIndex` survives the user's choice, and the first button is current
  when none is. The group is one tab stop, its current button; the others take
  `Qt.ClickFocus`. Left and Up go back, Right and Down forward, wrapping round and passing
  over a disabled button; Left and Right swap in a right-to-left layout. An arrow moves the
  focus (`TabFocusReason`, so the ring shows), then the index. When `currentIndex` is set
  while the focus is in the group, the focus follows it to the new current button (Qt
  refuses to drop the tab stop of the focused button, which would leave two). A
  `RailTab` can be disabled alone; a `SegmentedControl`'s model holds labels only, so it
  is disabled whole. `activated(index)` is the
  user's choice only (a click, Space, Enter, an arrow): a model is written there, not in
  `onCurrentIndexChanged`, which also fires while the bar is built.
- **`ChoiceList` and `ChoiceRow`** are for options that need explaining: stacked, each an
  icon, a text and a caption that wraps. A row can be disabled alone; its caption then says why,
  and only its icon and text are dimmed, so the reason stays readable. Screen readers hear the
  caption as the row's description. Focus and arrow keys work as in a `ChoiceBar` (`ChoiceOrder` has
  the one rule of which button is next). The base is not `ChoiceBar`'s, because a `T.TabBar` centers
  members of unequal height on one line. The list shows `currentIndex` and never sets it; its owner
  takes `activated`. With `currentIndex` -1 nothing is chosen yet: Tab reaches the first enabled row,
  which stays unchecked until the user chooses. A disabled current row leaves the list without a tab stop, so the owner makes
  another row current (`ExportDialog.chosenRow`).
- **API.**

  ```qml
  SegmentedControl { Accessible.name: qsTr("Units"); model: [qsTr("Metric"), qsTr("English")]
                     currentIndex: display.unitIndex; onActivated: index => display.chooseUnits(index) }
  Rail { Accessible.name: qsTr("Settings sections")
         RailTab { glyph: Icons.dark_mode; text: qsTr("Appearance") }
         RailTab { glyph: Icons.map; text: qsTr("Map") } }
  PickerField { Accessible.name: qsTr("Time zone"); model: display.zoneNames
                currentIndex: display.zoneIndex; onActivated: index => display.chooseZone(index) }
  IconButton { glyph: Icons.menu; text: qsTr("Menu"); onClicked: appMenu.toggle()
               Menu { id: appMenu; y: parent.height + Tokens.space1
                      MenuRow { glyph: Icons.settings; text: qsTr("Settings"); shortcutHint: "Ctrl ," }
                      MenuSeparator {}
                      MenuRow { checkable: true; text: qsTr("Light basemap") } } }
  ```

  A `SegmentedControl` and a `Rail` need an `Accessible.name`. The segments share the
  track's width equally, each asking for the widest label's room, so none elides at the
  control's own width. The `Rail` draws no surface: Settings has it on its own. A
  `RailTab` requires `glyph` and `text`. The current tab takes the accent, a filled icon and a tint.
  A `PickerField` is named by
  the label it sits under; its value and its `detail` are its description, and `textRole` picks the
  model's role to show. Its outline shows while it is hovered or focused, as a `TextField`'s, on the
  same internal `FieldBackground`. A `Menu` sits in the control that opens it, `Tokens.space1` away
  as every popup. That control's click calls the menu's `toggle()`: the first click opens the menu,
  the next closes it. The press alone does not close the menu (`CloseOnPressOutsideParent`), or the
  click that follows would open it again. A `Popover` works the same way. `MenuRow.shortcutHint` is
  text only; the shortcut is the caller's. A row's `detail` and hint are its description. A
  checkable row shows a check in the icon's place while checked and no glyph. A nested `Menu` gets a
  row with a chevron (`delegate`) and cascades: Right opens it beside its row, Left closes it
  (`cascade: true`, which Qt otherwise sets by platform). Qt focuses the submenu's first row with
  the same reason after a key as after a click, so the row of a submenu sets the submenu's
  `openedFromKeyboard` on Right, Space or Enter, and the first row shows the ring only then.
  `MenuSeparator` is the third piece of the menu group. The row of a nested `Menu` shows that
  menu's `glyph` and, beside the chevron, its `hint`: what is chosen in it ("Model").
- **`SwatchMenu`** is a `Menu` that chooses a color: discs four in a row, the chosen one ringed and
  checked, then its declared rows. It shows `chosen` and tells `picked(index)`. The arrow keys move
  over the discs as they stand, Down from the last of them to the first row under them. To screen
  readers each is a radio button with its color's name.
- **Popups.** `Menu` and the `PickerField`'s list set `popupType: Popup.Item`, since the
  style may otherwise choose a native menu or window, and both draw on `RaisedSurface`
  (internal; G4c) with `elevationMenu` and `surfaceSolid`. Their rows draw
  on `RowBackground` (internal): `surfaceHover` while highlighted, and the focus ring on the
  row the arrow keys reached, since `surfaceHover` alone is about 1.2:1 against the
  surface. A `Menu` is as wide as its widest row. The `PickerField`'s list sets
  `cacheBuffer: 0`: it makes its options before the popup has a size, and a `ListView`
  leaves an option made ahead culled (no hover, no click, absent from the accessibility
  tree) until it scrolls.
- **Keyboard, Qt's where it fits.** A `Menu` takes the focus when it opens, with no row
  highlighted; Down reaches the first enabled row, Space and Enter trigger, Escape closes,
  and Qt returns the focus to where it was. A closed `PickerField` changes its value on Up
  and Down (Qt's `ComboBox`); Space opens it, and Enter does too, on the key's release,
  because Qt's `ComboBox` closes an open list on Enter's release.
- **Roles.** Qt makes a `T.TabBar` a `PageTabList` and its buttons `PageTab`s: right for the
  `Rail` (each `RailTab` also sets `selected` while current), so `SegmentedControl` sets
  `Grouping` and its segments `RadioButton`.
- **What Qt 6.11 cannot expose.** The attached `Accessible` has no `expanded` state, so an
  open `PickerField` or menu is not announced as expanded; the list's or the menu's own
  nodes appear while it is open. Qt Quick gives a combo box no accessible value (only
  editable text has one), hence the description.
- **Tests.** `tests/ui/test_segmented_control.cpp`, `test_rail.cpp`, `test_picker_field.cpp`
  and `test_menu.cpp`. `control_checklist.hpp` gains `check_one_tab_stop_with_arrows` (one
  tab stop, the arrows round the group and back, the tab stop following the choice),
  `container_items`, `accessible_description` and `activation_keys` (Space, Return, the
  keypad's Enter: one table for every control); `check_disabled_is_skipped` takes the
  point to click, for a group with gaps between its members. The segmented control's test
  covers `activated` and a binding on `currentIndex`; the rail's covers a disabled member
  and focus before the index, seen from the tab. Each test of a popup opens it, so the
  harness checks its rows' text; they use G4c's popup helpers (`popup_named`,
  `open_from_keyboard`, `wait_until_opened`, `wait_until_closed`, `face_of`,
  `check_drawn_in_window`) and `check_requires`. A `PickerField` in a `DialogFrame` closes
  its list on the first Escape, keeping the focus, and the dialog on the second. A later harness
  check could fail on any unnamed interactive node; today a required name is enforced by `required`
  (`RailTab.text`) or by each test's exact tree.
- **Tokens added**: `railTabWidth`, `railTabHeight`, `badgeSize`, `badgeRing`.
- **Values** are A2's (`Segmented`, `Rail`, `Field`, `MenuRow`, `AppMenu`), apart from
  these:

  | What | A2 | Now | Why |
  |---|---|---|---|
  | Segmented track inset | 3 | `space1` (4) | the 4/8 grid |
  | Segment corner | 7 | `radiusSmall` (6) | the radius scale |
  | Chosen segment's outline | `outline` (about 1.1:1 against the track) | `outlineControl` | D97: a control's own boundary meets 3:1, here against `surfaceSunken` |
  | Rail tab | 52 × 56, 2 px inset, 2 apart | 48 × 52, `space1` apart | the 4/8 grid |
  | Rail and menu icons, field icon and chevron | 22, 18, 16 | `iconSize` (20) | one icon size |
  | Rail label | 10 | `captionSize` (11) | 10 is the overline's size, which is upper case |
  | Current rail tab's icon and label | `accent` | `textAccent` | as G4a: `accent` on `accentSoft` fails 4.5:1. |
  | Badge digits | 9, bold | `captionSize`, `weightSemiBold` | the type scale |
  | Field height | 36 | `controlHeight` (34) | as G4a |
  | Field outline | on hover | on hover and focus | as `TextField` |
  | Menu padding; row padding and gap | 6; 10 | `space2` (8) | the 4/8 grid |
  | Menu row corner | 8 | `radiusSmall` (6) | the radius scale |
  | Menu row with detail | 48 in one menu, 34 in another | 46 (`verticalPadding` `space2`) | one rule from the content |
  | Segment and rail tab hover, press; keyboard ring on rows | not in A2 | state layer; focus ring | |
  | Picker's list | not in A2 | the menu's surface and rows; a `textAccent` check on the current value | |

As built (G4c; `src/ui/qml/design/`, tests `tests/ui/test_modal_host.cpp`,
`test_dialog_frame.cpp`, `test_toast.cpp`):
- **`ModalHost`** is a `T.Dialog`, a `T.Popup` subclass: a `Popup` takes no `Accessible`
  properties (Qt warns, "must be attached to an object deriving from Item or Action"), and
  only a `Dialog` gives screen readers a name, its `title`, which every `ModalHost`
  requires and a bare one does not draw. It has
  `popupType: Popup.Item`, `modal` and `focus`, and is centered on the overlay inside
  `space6` margins. Its scrim is `T.Overlay.modal` in `Tokens.scrim`, and its background a
  solid raised surface (`elevationMenu`). It closes on Escape only: a click on the scrim
  neither closes it nor reaches what is under it. Tab and Shift Tab cycle through its own
  controls (Qt makes a popup's item a tab fence). As it opens it remembers the window's
  active focus item and whether that item showed its ring; once it has closed, by any
  route, it gives the focus back for the same reason, so the opener's ring shows again after
  a keyboard open and not after a click. An opener that is destroyed, hidden or disabled by then
  cannot take the focus: `focusFallback` takes it, if the caller set one. A dialog that closes under
  another one (the quit question) leaves the focus to that one. On open the focus is on the dialog
  itself; a caller that wants a field focused calls its `forceActiveFocus()` in `onOpened`. A bare
  `ModalHost` closes by Escape only, so its content supplies a pointer way to close it (a button
  that calls `close()`). While a `ModalHost` shows it counts itself in the singleton `OpenDialogs`.
  Code that has to wait for a dialog reads `OpenDialogs.anyOpen`, so nobody keeps a list of the
  dialogs.
- **`DialogFrame`** is a `ModalHost`, so there is one way to make a dialog; the About
  dialog is one. Its header holds an optional icon tile (`glyph`), the title, an optional
  `subtitle`, the `headerControls`, if any, and a Close `IconButton`; Tab goes through them in that
  order. Its footer holds the `buttons`, laid out at its right end, and shows only when there is
  one; a button apart from those (`leadingButtons`: Remove shift) stands at its left end. Both are laid out in the dialog's content, not in `T.Dialog`'s `header` and `footer`, which
  Qt adds after the content among the popup's children, so that Tab and screen readers would reach
  the body first. Callers do not set `header`, `footer` or `standardButtons`: `buttons` is the way
  to add buttons. The body is the dialog's children, inside `bodyPadding` (`space6`; 0 for a body
  that lays out its own edges); a dialog without a set size takes its body's implicit size, as a
  `Card` does. The lines under the header and over the footer are `Divider`s (internal: `divider` at
  `outlineWidth`). The title label is ignored by screen readers (it is the
  dialog's name); the subtitle is read as text, since a `Dialog` cannot take an
  `Accessible.description` either.
- **`Toast`** is a `T.Control` (`AlertMessage`, named by `title`, described by `body`):
  the kind's filled icon, the title, the body, a `Button` per label in `actions`
  (`Secondary` first, `Quiet` after), a Details `IconButton` when `details` is not empty,
  which shows them under the toast (checked to screen readers while shown), and a Close
  `IconButton`. It never removes itself: Close and Escape signal `dismissRequested`, an
  action `actionRequested(index)`. It announces itself when created, and again when its kind or
  title changes (`Accessible.announce`), assertively for an error. The toast area announces nothing.
  Created means shown, so the area must not recreate the delegate of a toast already on screen (no
  model reset, no recycling `ListView`). Its `kind` enum (`Toast.Info`, `.Success`, `.Warning`,
  `.Error`) has `app::Toast::Kind`'s order, which a test pins, so the model's `kind` role binds as
  an int. QML cannot name the app's enum: its keys are lower case, and QML reaches only enum keys
  that start with a capital. The toast area (`src/ui/qml/ToastArea.qml`, §6.6) binds a model row
  with `required` on each role's property, `dismissRequested` to `dismiss(index)` and
  `actionRequested` to `act(index, action)`, and gives the focus back when a toast holding it
  leaves. Its owner may cap a toast's width (`maximumWidth`, decision 100): the body gives up width
  first and wraps, down to `Tokens.toastBodyMinWidth`. Below that the toast is stacked: the body
  goes under the title, and the buttons of a toast with actions go under both. The title elides only
  past that; the buttons always show.
- **Shared pieces.** `RaisedSurface` is the face, outline and shadow of `Card`, `Toast`,
  `ModalHost` and the chart's readout card. Tokens added: `toastHeight` (48; the pill's ends are half
  circles of it) and `toastTextMaxWidth` (360; the title elides, the body wraps past
  it). The contrast test adds the toast icons (`textAccent`, `positive`, `warning`,
  `danger`) at 3:1 on `surfaceSolid`. Test helpers added to `control_checklist.hpp`:
  `load_controls` takes a window size; popup helpers (`popup_named`, `is_open`,
  `open_popup`, `wait_until_opened`, `wait_until_closed`, `open_from_keyboard`,
  `check_drawn_in_window`); `face_of`, the face of a raised surface; `check_requires`, a
  required property's load failure; and `Announcements`, which catches
  `Accessible.announce` through QAccessible's update handler. The plain-text check
  (`mov/test/plain_text.hpp`) now also walks the popups declared in every item it reaches, so a
  popup in a delegate, or one shown in a window of its own, is checked too.
  Qt lists an item hidden with `visible: false` among its parent's accessible children.
  `QuickHarness::accessibility_tree` leaves such nodes and their subtrees out, as the platforms do
  (macOS's bridge ignores them; AT-SPI and UI Automation report them as not showing).
- **Values** are A2's (`DialogFrame`, `Toast`, the scrim of `Main`), apart from these:

  | What | A2 | Now | Why |
  |---|---|---|---|
  | Dialog corner | 20 | `radiusLarge` (16) | the radius scale |
  | Dialog title | 18 px | `titleSize` (17) | the type scale |
  | Dialog icon tile, its icon | 36 px; icon in `accent` | `controlHeight` (34); icon in `textAccent` | one height; `accent` on `accentSoft` fails 4.5:1 (G4a) |
  | Dialog header, footer | header 76 px high, footer 64 | `space5` above and below the header's tallest part (about 77), `space4` around the footer's buttons (66) | the 4/8 grid |
  | Dialog body | no padding | `bodyPadding`, `space6` by default | A2's bodies padded themselves |
  | Toast shadow | the card's at 1.3 times | `elevationCard` | no token for 1.3 |
  | Toast actions | text links, the first in `accent`, the others `textSecondary` | `Button`s: `Secondary`, then `Quiet` | a link is not a button to screen readers or Tab; no text-button variant |
  | Toast Close | 28 px, 16 px icon | `IconButton` (34, icon 20); right padding `space2` | one height, one icon size |
  | Toast padding | 16 px each end | 16 left, `space2` right (beside Close) | the 34 px button |
  | Toast kinds | success, error, progress | info (`info`, `textAccent`), success, warning (`warning`, `warning`), error; no progress | the model's four kinds |
  | Toast details | not in A2 | Details button and the details under the toast | the model's `details` role |

### 6.5 Frosted cards

The costs behind this design are in §2.2.

- **One shared backdrop.** The main window owns one `Backdrop`, which exists only while
  `Tokens.frosted` is true. It has three parts:
  - a `ShaderEffectSource` of the map at a quarter of the window's logical size
    (`textureSize`);
  - one `MultiEffect` blur of that copy (`autoPaddingEnabled: false`);
  - a source of the blurred result.
- **One shader per card.** Each `Card` draws one `ShaderEffect` (fragment shader built with
  `qt_add_shaders`). It samples the blurred texture at the card's own position (a uniform
  from `mapToItem(map, 0, 0)`), applies tint and saturation, and cuts the rounded corners
  with a signed distance function. A card that slides updates the uniform every frame of its
  transition. Menus and dialogs stay solid.
- **The rule** is `view::frosting_enabled(TranslucentPanels, RendererFacts,
  ContrastPreference, WatchdogState)`. `TranslucentPanels` is the
  `appearance/translucentPanels` setting (G8 adds the key); the contrast and the watchdog
  state are never settings. Cards are frosted only when all four hold:
  1. the setting is Auto or On (Off forces solid; On skips conditions 2 and 4);
  2. the renderer is a GPU: `graphicsApi()` is not `Software`, `deviceType` is not
     `CpuDevice`, and the device name contains none of `llvmpipe`, `SwiftShader` or
     `Basic Render Driver`;
  3. `contrastPreference` is not `HighContrast`;
  4. the watchdog has not tripped.
- **Renderer facts and the watchdog** (G8; the facts are there, `ui::renderer_facts`):
  - **Driver info.** It reads `rhi()->driverInfo()` on the render thread in
    `sceneGraphInitialized` (direct connection) and posts the values to the GUI thread.
  - **Lifetime.** It stops sampling on `sceneGraphInvalidated`.
  - **Samples.** While the map moves, it takes timestamps on the render thread in
    `beforeFrameBegin` and `afterFrameEnd` (direct connections), plus
    `lastCompletedGpuTime()` when timestamps are enabled. It posts every frame's start
    (`view::FrameClock`) and render cost (CPU plus GPU) to the GUI thread. The view, not the
    ui, discounts an interval that spans an idle gap (over 100 ms).
  - **Decision.** `view::watchdog_trips(samples)` trips when the lower median render cost
    over the latest 2 s of movement (`view::judged_frames`) exceeds 25 ms with frosting on.
    G8 holds the result as a `WatchdogState` latch that only trips: frosting then stays off
    for the session. Samples before `judged_frames` may be dropped. The decision measures
    render cost, not frame interval, so a slow drag on a fast GPU, or GUI stalls that bunch
    frames, cannot trip it. The three thresholds are provisional until GH2.
  - **Tests.** Both of those cases are test samples.
- **Platform settings.** Qt has no API for macOS "Reduce transparency" or Windows
  "Transparency effects"; the setting covers them.

### 6.6 Shell layout

The approved mockup, described:

- **Top row:**
  - **Brand card:** the app name, plus a menu button with New, Open, Open recent, Save,
    Save as, Add data, Export, Settings, Check for updates, About and
    Quit. Open recent is a submenu, disabled while it is empty, and Export is while there is
    no chart to export and no export to cancel. New, Open and Quit ask first while the session
    has unsaved work (a log out too), and Quit while an export is being saved (decision 129). The window's title
    names the session, with an asterisk while it has changes (`phase6-design.md` §6.8).
  - **Station search field** in the middle, showing its Ctrl K hint.
  - **Global actions** at the right edge: theme, help, settings.
- **macOS** also gets a native menu bar with the same items (D75): a Controls `MenuBar`
  (native since 6.8), created only on macOS.
- **Left:** the Data card (a labeled icon with a project-count badge),
  which opens and closes one collapsible panel. The Query tab is gone (decision 120).
  - **Data panel:** "Projects" first: the project layers and a drop hint. With no project
    the section is a drop zone, 84 px high and dashed; with projects, a line. Each layer's row
    (`ProjectRow.qml`): a ring in its color, its name, elided in the middle, and under it what it
    is used as and its datum or shift ("Model · raised 0.12 m"); then the eye (filled while shown,
    struck while hidden) and the menu (`ProjectMenu.qml`): Rename…, Color, Line style (disabled for
    a layer of predictions alone, with the reason under it), Use as, Units and datum…, Shift…, Zoom
    to and Remove. "N stations · span" (UTC) shows with the whole name when the name is pointed at
    or a button has the keyboard's focus, until Escape, and is part of the eye's description. Where
    later layers cover some of its stations, a third line says how many. A removed row gives the
    focus to the one in its place.
    The Data card's badge counts the layers. The Add data button is pinned at the panel's foot.
  - **Then "Observation networks"** (D113): a heading with the network count and Collapse all,
    a filter, and the network tree. A tree row is a region, a network (its color dot) or a
    station type (§5.2), indented by level. A region or network has a chevron, a caption, and
    an eye for every type under it: filled while all are shown, an outline while some are,
    struck while none is. A type has a switch. A click on the eye of a row that draws anything
    hides it, and the next gives back what it showed. The networks' names start in one column,
    a type's under its network's. Where a region has several countries, a network's caption
    starts with its country ("Norway · Tide predictions off"). There, and on a region's row,
    the name has the whole first line and the count is on the caption's, so that "Australia
    and New Zealand" and "Environment Agency (England)" are not cut short. A region that is
    off shows no count: its caption has the line. A longer name or caption is elided, and both
    show in whole when the row is pointed at. All counts end in one column, since the eyes and
    switches share one as wide as a switch's track. Rows are 34 px apart, networks 4 px more.
    A type row counts its type's stations in view even while its switch is off: that is what
    switching it on would draw. A network row counts the stations drawn, each once, so its
    count is not the sum of its type rows. A region row sums its networks.
- **Right:** the Details panel (§4.7), its height capped. Under its header the Details bar
  (decision 118): Parameter, Datum (CO-OPS) and Range, kept through a failed fetch. The
  chart's units line opens the units quick menu; units and zone live in Settings › Units &
  time (decision 120).
- **Bottom:** toasts in the center; map controls, scale bar and attribution at the right
  edge.
- **Overlays:** Settings, Add data, Export and About in `DialogFrame`, over a scrim.
- **First-run card**, until dismissed: what the app does, the drop hint, and the note that
  the update check is on, with a link to the setting (D76).
- **Shortcuts** (D63; Ctrl is Command on macOS):
  - Ctrl K: search;
  - Ctrl ⇧ O: Add data;
  - Ctrl N, Ctrl O, Ctrl S, Ctrl ⇧ S: New, Open, Save and Save as, of the session;
  - Ctrl ,: Settings;
  - Ctrl Q: Quit;
  - Esc: close the topmost popup.

As built (G9; `src/ui/qml/Shell.qml` and its parts, `src/app/include/mov/app/first_run.hpp`;
tests `tests/ui/test_shell.cpp`, `test_shell_commands.cpp`, `test_toast_area.cpp`,
`tests/app/test_first_run.cpp`):
- **Layout.** `Main.qml` holds the map and, over it, one `Shell`: `TopRow` (brand card with
  `BrandMenu`, search card, global actions with `HelpMenu`), the drawer (the Data button and
  `SidePanel` on one card),
  `DetailsFrame`, `FirstRunCard`, `ToastArea`, and the Settings, About and Keyboard
  shortcuts dialogs. The map's own children are unchanged. What the card shows, a station or
  the compared stations, is one `CardShown` (`StationShown`, `CompareShown`): title, subtitle,
  glyph, chart, the chart's accessible name, and `refresh()`. `Shell.cardShown` picks it once, for
  the expanded chart, the Expand button and Refresh. The window's minimum size is
  `Tokens.windowMinimumWidth` × `windowMinimumHeight`, 960 × 600 (D100).
- **Commands.** `ShellActions` holds one `Command` per command, and `all`, every one in the
  brand menu's order (a test checks it is whole): a `T.Action` with a `glyph`, its `keys`
  and `keysText` (`Shortcut.nativeText`: "Ctrl+K"; "⌘K" on macOS). Each key is handled in
  one place (D102): without a native menu bar, by the command's own `Shortcut`, never
  `Action.shortcut`, which an Action also registers through each menu row; on macOS
  (`keysInMenuBar`, set by `Main.qml`) by the native menu bar's items, which show the key
  equivalents. There the keys belong to `Command.menuBarAction`, and the `Shortcut` is off
  (unverified on a Mac, as is Qt moving Settings, About and Quit to the application menu). The
  `Shortcut`s belong to the window and are inert while a modal popup holds the focus. The menu bar
  is not under the scrim, so all its items but Quit are disabled while a dialog is open
  (`OpenDialogs.anyOpen`). `BrandMenu` and `MacMenuBar` hold the same commands; the tests load
  `MacMenuBar` on every OS and check. Disabled until their phase: the session commands (Phase 6).
  Export is enabled with a chart to export, or an export to cancel
  (`Shell.exportOffered`), and not while its save dialog is open (`ShellActions.canOpenExport`).
  Refresh is enabled while the card's button is on; its keys are the first of `QKeySequence::Refresh`. A key
  held down triggers its command once.
  Settings opens through one function, `Shell.openSettings(section)`; the dialog forgets the section
  on close. Dialogs open through `Qt.callLater`, so a menu row lets its menu close first and the
  dialog gives the focus back to the menu button.
- **Help** (D101) is a menu: Show welcome card (the first-run card again, still
  dismissed), Keyboard shortcuts (`ShortcutsDialog`, every enabled command with keys, from
  `ShellActions.all`) and Documentation (`Shell.openLink`, which passes only the project's pages
  on to `linkRequested`; `Main.qml` opens them in the browser). The brand menu and the macOS Help
  menu hold the three too.
- **Theme.** The theme button sets Light or Dark explicitly; System is in Settings.
- **The Data card and panel: a drawer (D104, D164).** One `Card` (`drawer`), which closed holds the
  Data button (`DataButton.qml`) and open the Data panel: `SidePanel`, a surface-less `T.Pane` with
  Hide panel, a content slot for the page, which `Shell.qml` declares (`DataPanel`), and a `footer`
  pinned under the scrolling page, the Add data button.
  - *The button* is one item in both states, so the focus stays on it and it is never hidden. Closed,
    it is an icon over its caption (48 × 52, the card 64 × 68). Open, it is the panel's header: the
    icon filled in the accent, in line with the page, and the title 10 px beside it, level with where
    the closed one's middle was. Its name is "Data" in both; its description says "expanded" or
    "collapsed" (Qt's `Accessible` has no such state) and counts the project layers, as the badge at
    its icon does.
  - *Size.* Open, 328 px wide (`Tokens.sidePanelWidth`), down to 8 px above the map's controls
    (`MapLayout.aboveControls`), so Add data and the bottom edge stay where they are as groups open
    and close, and nothing of it is ever over a control of the map.
  - *The page.* The content is 296 px wide with `space4` at each side, the scroll indicator
    in the right one. A page taller than the panel scrolls; a hairline across the panel,
    over the footer, shows only while the page goes on under it.
  - *Opening.* The button opens and closes it. Hide panel, or Esc with the focus inside, closes it
    too, and the focus goes to the button. It never opens on hover. `app::SidePanelState` remembers
    whether it is open (`state/sidePanelOpen`); at first it is closed.
  - *Tests:* `tests/ui/test_shell.cpp` ("The drawer …" cases), `tests/ui/test_data_button.cpp`,
    `tests/app/test_side_panel_state.cpp`, `test_map_keys.cpp` (the map's controls beside it);
    pictures by `mov_ui_tests "[panel-screenshot]"` and `"[place-screenshot]"`.
- **Data panel (G17, D113).** Projects first, then Observation networks.
  - *The tree's rows* are a pure function in `view`: `view::NetworkTree`
    (`network_tree.hpp`) over a `NetworkList`, the networks with their country
    (`view::Country`, a `CountryCode` or `International`), display rank and types. The
    list's order is the networks' identity (`network_table`, `io::CatalogProviders`) and
    is never shown; the tree orders regions (home, A–Z by English name, International)
    and, within one, the home country's networks first, then by country name, and a country's
    by `display_rank`. With networks of fewer than two regions there is no region row.
    `rows(shown, groups, filter)` gives the visible rows with depth, open state, coverage
    (all, some, none) and caption.
  - *Regions.* `view::Region` is a closed enumeration: North America, Europe, Australia and New
    Zealand, Japan, International. Each row of `view::country_table` names its country's region; a
    country outside them has no row until it has a network. A network's row names its country
    (`NetworkTree::named_country`) where `country_table` has several countries in the region,
    whichever are installed (so never under Japan); but not while all the networks are of one
    country, as CO-OPS, USGS and NDBC are.
  - *Captions.* A region: with none shown "Off" and its countries where it has several ("Off ·
    Australia, New Zealand"), or else its networks; its one network's name, while it is closed
    (open, the network's own row says it); or "4 networks · 3 on", where a network is on when
    any type of it is. A closed network: "Off", or the types that are off ("Fixed stations
    off"), or nothing. An open network has none.
  - *Open state.* A network starts open, a region closed except the home region. The
    user's openings and closings are `view::GroupStates` (`region:europe`,
    `region:australia_new_zealand`, `network:ndbc`), kept in `state/networkGroups`; a group
    not in it takes its default, an unknown key is kept.
  - *The filter* is words, folded as search folds (`app::fold_for_search`). A row matches
    when every word is somewhere on its path (region, network with the country its row names,
    and type), in any order, and at least one is in its own row: "noaa tide" and "tide noaa"
    both find CO-OPS' tide predictions, "noaa" finds the network, not each of its types, and
    "norway" finds Norway's networks, "europe" the region. This is the
    app's one filter rule (`view::matches_words`, `word_match.hpp`). Each word is marked
    where it is in a name or a row's country, accents or not ("hydrometrie" marks "Hydrométrie").
    While there is text, a row shows if it, an ancestor or a descendant matches, and the
    groups above each match are open; the user may still close one, but that is not
    saved. Clearing the text gives back the saved state. The caption reads "4 types match in 3
    networks", or with no match "No network or type matches “xyz”" and a Clear button.
  - *Which types are on* is remembered (`state/networkTypes`, D122; `view::TypeStates`). A
    first run, one whose settings are all at their defaults, starts with the default types,
    but only the home region's networks when the tree has a region level and the home region
    has a network. What it starts with is saved at once, so later starts show what the user
    left on. A type that the saved switches lack (a network's that came later, or all of them
    in a file from before the key) is as on a first run, so a new network abroad stays off
    (`NetworkTree::saved_shown`). A session file's are read the same.
  - *What a click does* (`view::LastShown`) on an eye or a switch, and Space on a row: a row
    that draws anything is hidden, whether all or some of it was shown. A hidden one shows
    what it showed before it was hidden, by whichever click; else its types that are on by
    default; else all of them. So a region hidden and shown again has the same networks and
    types as before, and the tide predictions stay off. This is kept for the run of the app.
    The eye's tooltip says what the click does ("Hide the networks of Europe"), and so does
    the row's description to a screen reader.
  - *The home region* is that of the home country, or none for a country outside every region.
    *The home country* is what the system says (`app::system_country`): on macOS the
    Region and on Windows the regional format (`QLocale::territory()`); on Linux the
    country of the first language of `QLocale::uiLanguages()`, since `territory()`
    replaces a pair Qt has no data for (de_CA gives Germany), then `territory()`. The
    United States' territories count as the United States (provisional, owner to
    confirm).
  - *The model.* `app::NetworkTreeListModel` (`StationLayers.networkTree`) holds the tree, the
    shown types and the counts; it inserts and removes the rows a group's opening or
    closing changes (never a reset), so the delegates and their focus stay.
  - *QML.* `NetworkTree.qml` is one Tab stop, `Accessible.Tree`: ↑ ↓ move, → opens or moves
    in, ← closes or moves to the parent, Enter opens or closes, Space shows or hides, Home and
    End, `*` opens the row's group and those beside it, Esc clears the filter, a printable key
    goes to the filter (at most 100 characters). The current row holds the focus, so the panel
    scrolls to it; the ring shows while the keyboard brought it. Each `NetworkTreeRow.qml` is
    a `TreeItem` named "NOAA CO-OPS, some types shown, 2 in view, expanded", "Kartverket,
    Norway, hidden, collapsed" or "Europe, some networks shown, 1 of 3 networks, 740 in view,
    collapsed", and described "level 1, Space hides it", checked or mixed with its coverage:
    Qt Quick's `Accessible` has no expanded state or level, so the name and description carry
    them. What is said of the state is the tree's (`TreeRow::spoken`): shown, some networks or
    types shown, or hidden, then the caption's facts in the same words ("Fixed stations
    hidden"). The count is said where it is drawn. Its eye and switch take no focus; a screen
    reader's toggle action clicks them, and its press opens or closes a group. ↓ in the filter
    moves into the tree, onto the first match.
  - Tests: `tests/view/test_network_tree.cpp`, `tests/view/test_type_states.cpp`,
    `tests/app/test_locale_country.cpp`, `tests/app/test_network_tree_list_model.cpp`,
    `tests/ui/test_network_tree.cpp` (the region tree on the planned networks, and the
    screenshots `network-tree-*.png`), the Data panel cases of `tests/ui/test_shell.cpp`.
- **Query and Details.** `DetailsFrame` is a frame with its
  title, Close (which clears the selection) and a default content slot, which G10c fills;
  it shows while `Selection.active`, its height capped above the attribution (`MapLayout`).
- **First-run card.** `FirstRun` (app) shows it until `dismiss()`, which stores
  `state/firstRunDismissed` (§4.10) and does nothing once dismissed; `updateCheckOn`
  follows the update setting, and the update note shows only while the check is on (D76).
  Its "Update settings" button opens Settings at `updates`. It sits right of the side panel,
  narrower in a narrow window. While Details leaves it no room, it hides
  without being dismissed, and it returns when Details closes.
- **Toast area.** A `Column` over a `Repeater`, not a `ListView`: a row that comes or goes
  never remakes the delegates on screen, so no toast is announced for being moved. Each `Toast` binds
  its row's roles as `required` properties and dismisses and acts through
  `NotificationListModel`. `MapLayout` says how wide each may be and where the area is
  centered, in the window or beside Details, and keeps it above the map's controls.
- **Focus** (one rule, stated in `Shell.qml`; `FocusReturn`). When the toast that holds
  the focus leaves (dismissed, acted on, expired or withdrawn), the focus goes back to the
  last item outside the area that had it, or, if that item is destroyed or hidden, to the
  map (`focusFallback`), with the ring only if the keyboard had brought it there. Details
  closing with the focus inside (Close, or the selection cleared elsewhere) and the
  first-run card's Dismiss give it to the map. When a part of Details goes and Details stays, the
  focus goes to the part in its place, so it is never on an item that cannot show its ring. A fetch
  takes it from the chart, a chip or Expand to Cancel, and when the data land it goes to the chart.
  A failure or a cancel takes it to Retry, and a message without Retry to Close. Hide panel gives it
  to the Data button; a dialog gives it back to its opener.

### 6.7 Motion

Decision 147. An animation does one of three jobs, or there is none:

- **origin:** it shows what brought a thing: a menu from its button, a toast from the edge;
- **change:** it shows what is new: a line that arrived, a row that was added;
- **continuity:** it keeps one thing in sight while it changes: a card that grows.

Two rules limit motion. It never makes anyone wait: input and focus work from the first frame, and
leaving is quicker than arriving. And what is done often or from the keyboard is instant.

**Durations:** `durationShort` 120 ms, `durationMedium` 200, `durationLong` 300, all with
`Tokens.easing` (OutCubic). In: opacity 120, movement or scale 200. Out: opacity 120. A chart's new
lines have their own, `durationDraw` 800 with `easingDraw` (InOutQuad): they are drawn, and with
OutCubic half of the plot would be there after a fifth of the time.

| What | In | Out |
|---|---|---|
| Data panel | the card grows from the tab, 200; the page fades in over the last 120 and slides 8 px | page 60, card 120 |
| Menus, field lists, popovers | fade 120; 8 px away from the opener and scale .96 → 1 about the corner next to it, 200 | fade 120 |
| Submenu | the same, from its row's side | fade 120 |
| Dialogs | scrim 200; fade 120, scale .96 → 1 about the center, 200 | fade 120 |
| Expanded chart | the same, about its top right, where the Expand button is | fade 120 |
| Details or Compare card, when nothing was shown | from 24 px right: fade 120, move 200 | fade 120, 24 px right |
| Details card's height | 300 | 200 |
| Toast | rises 16 px: fade 120, move 200; those above move up with it | fade 120, sinks 8 px; the rest close up, 200 |
| First-run card | rises 8 px: fade 120, move 200 | fade 120 |
| Drop overlay | fade 120 | fade 120 when the drag leaves, none on a drop |
| Project row, compare row | fade 200 | fade 120 |
| Tooltip | fade 120, after its delay | none |
| Switch's knob | 120 | 120 |
| Map's flight | 300 | |
| Chart: new data | lines revealed left to right, 800 | |
| Chart: residual pane | the card grows, 300; the pane fades in over the last 180 | pane 80, card 200 |
| Chart: the compare measure, Chart or Table, Overlay or Stacked | the old view fades out over the new, 120 | |
| Chart: "whole range" | the wheel's glide | |

`docs/chart-design.md` §7.1 says how the chart's rows and the card's height are made. If the first
card's data come while it still slides in, the card slides and grows at the same time.

**Instant, on purpose:**
- in the Data panel: the Data button's color and fill, the tree's rows, chevrons and Collapse
  all, the eyes;
- on input: typing, the filter's marks and the search panel, hover, press and the focus ring;
- on the map: its rings and labels;
- on a chart: its datum, units and zone, a refresh that appends, the crosshair, a series' chip, the
  overview's window;
- the theme.

**When things move.** `Tokens.motion` is an input, off until something turns it on, so nothing moves
in a test unless the test asks for it. `Main.qml` turns it on when Settings' Reduce motion is off
and the renderer is a GPU (`ui::tell_renderer` reads the driver once the scene graph is up,
`view::renders_on_gpu` judges it). While `motion` is off every duration is 0 and no pictures are
taken. Qt 6.11 cannot tell what the platform's own reduced-motion setting is.

**How.** Motion is drawn over a state that has already changed:
- **Popups** (`PopupMotion`) open and close at once, as without motion. Their items are moved,
  scaled and faded in; what fades out is a picture of them (`Leaving`). Qt's own `enter` and `exit`
  transitions are not used, because too much would come only when they end: `opened`, what waits for
  it (the first focus in a dialog, a menu's shortcuts), and the focus going back. And a popup on its
  way out would still count as open (`OpenPopups`).
- **`Leaving`** is one `ShaderEffectSource` picture, taken in the next frame. It takes no event, is
  not in the accessibility tree and destroys itself. A popup or a card that comes back meanwhile
  fades in from the picture's opacity. By the time the picture is taken the popup is closed, and
  `visible` is false for everything in it. So a layout in a popup or a toast must test the reason
  that an item shows (`control.detail !== ""`), never the item's `visible`.
- **Cards over the map** (`CardMotion`: Details, the first-run card) do the same with their
  `visible`. So do toasts, in `ToastArea`, whose rows go when the model's do. Details is emptied as
  it hides, so what fades is an empty card of its last size.
- **The drawer** (`DrawerMotion`) grows its card, and the Data button goes to its place in the
  header with it; the page has its final size from the start and is clipped. `MapLayout` uses the
  drawer's final size, so what stands beside it moves once.
- **Rows** (`RowMotion`) are the one thing that waits: a removed row leaves its model after its
  fade. A second Remove meanwhile takes it out at once.
- Animations have `to` and no `from`, so when the user changes their mind a motion turns round from
  where things are.

---

## 7. Fonts and icons: bundling and licenses

| Font | Files | License | Source |
|---|---|---|---|
| Inter 4.x | `Inter-Regular`, `-Medium`, `-SemiBold` (weights 400, 500, 600; about 410 KB each), not subset | SIL OFL 1.1; Inter declares no Reserved Font Name | upstream release, version and SHA-256 pinned in `src/ui/qml/design/fonts/SOURCES.txt` |
| Material Symbols Rounded | the variable font (about 15 MB upstream), subset to the codepoints in `Icons.qml`, keeping the `FILL`, `wght`, `opsz` and `GRAD` axes | Apache-2.0 | upstream commit and SHA-256 pinned |

- **`tools/subset_icons.py`** writes the subset font and `Icons.qml` from upstream's
  `.codepoints` file and a list of used names (`icons.txt`). It uses fontTools `pyftsubset`,
  which is added to the dev image. A pre-commit hook, `icon-font`, runs `--check`, as the
  `icons` hook does for `tools/make_icons.py`. As built: the subset keeps the `rclt` feature,
  whose feature variations swap in the filled glyphs at `FILL` 1, and drops the `rlig`
  ligatures. Qt applies the `FILL` axis to the outlines but not that substitution, so a
  "filled" star showed its outline (G13a): the script also gives each filled glyph its
  own codepoint, the icon's plus `FILLED_OFFSET` (U+F0000, Supplementary Private Use
  Area-A), in a format 12 cmap, and `Icons.filledGlyphs` maps each icon to it; `Icon`
  shows that codepoint when `filled` (FILL stays 1). `tests/ui/test_icon_button.cpp`
  checks the pixels: a filled star is solid at its center, an outline one hollow. The
  script downloads the pinned upstream files once into a cache, also verifies
  the Inter files against `SOURCES.txt`, and writes the icon font's notice (below).
- **Resources.** The fonts are `RESOURCES` of the Design module, compiled into the binary, so
  they reach all three packages without install rules. Each file stays under pre-commit's
  1000 KB cap.
- **Registration.** `ui::register_fonts()` calls `QFontDatabase::addApplicationFont` before
  the engine loads, and sets Inter at the body size as the application font. `--self-test`
  fails if `applicationFontFamilies` lacks Inter or Material Symbols Rounded, so the package
  smoke test catches a missing font. As built: `register_fonts()` returns a
  `FontRegistration` (families registered, files that failed), which `run_application`
  passes to the self-test's `check_fonts`.
- **Fallback.** Glyphs Inter lacks, such as CJK station names, fall back through Qt's font
  merging.
- **Notices.** `packaging/licenses/fonts/Inter-OFL-1.1.txt` and
  `MaterialSymbols-Apache-2.0.txt` go under `third-party/fonts/` in each package's license
  directory (`docs/packaging.md`).
  - Apache-2.0 §4(b): the notice says the icon font is a subset made by
    `tools/subset_icons.py` and names the upstream commit. The script writes it, and also
    names the subset in the font's own name table (description, name ID 10).
  - Apache-2.0 §4(d): an upstream NOTICE file, if there is one, is included. Upstream has
    none at the pinned commit; the script fails when a new pin has one.
  - The smoke test checks that each package's license directory holds both files.
- **Source.** The fonts and the script are in the repository, so the release source archive
  carries them (D29). `SOURCES.txt` lists the upstream URLs and checksums.

---

## 8. Testing

| Tier | What | Label |
|---|---|---|
| `core`, `io`, `view` | `PointIndex` against brute force on seeded random sets: duplicates, poles, the antimeridian, empty, one point. `distance` and bearing tables. Mercator round trip. GeoJSON goldens, parsed back with nlohmann. Payload invariant on every catalog fixture. `station_types` tables. `pick` with overlaps, ties and disabled types. Radius table monotone. Presets. Menu rows against `offered` (`STATIC_REQUIRE`). `make_request` and every `QueryProblem`. `resolve_dark`, `frosting_enabled` and `watchdog_trips` truth tables. `parse_user_settings` and `serialize_user_settings` round trip, and each bad value. | every preset; 90 % gate |
| `app` view-models | Built over `AppServices` parts, with a `FakeTransport` replaying cassettes and a `mov::test::ManualTime`, under `QCoreApplication`. Selection fetch per provider. Reselection cancels: the job's exchange aborts and `Network::live_jobs() == 0` after `drive`. The stale-drop counter stays 0 (asserted: a cancelled chain never runs its stage, §4.3). Stall, Cancel (restore and `Cancelled`), Retry. Units or zone change without a refetch. USGS series then data, cancelled in either stage. `adopt` emits nothing. Startup and refresh. Favorites resolution. Search ranking. Settings writer: debounce, flush, failure, quit. Toasts: expiry, cap, sticky errors, actions after the source is gone, withdrawal. Add data statuses and the silent rule. | `qt`, every CI OS |
| QML | `mov::test::QuickHarness` (D72) loads a component in a fresh offscreen engine. It sends key and mouse events with `QCoreApplication::sendEvent` (§2.1: `QTest` helpers call `processEvents`), dumps the `QAccessibleInterface` tree, and waits only through `drive_until`. One test per control (the checklist of §6.4). Panels with real view-models: Query reflects capabilities, Data type rows and counts, search keyboard flow, `ModalHost` focus return. | `qt` |
| Drops | Drags injected with `QWindowSystemInterface::handleDrag`/`handleDrop` (`Qt6::GuiPrivate`, tests only): files on the map, mixed URLs, text refused, a folder refused, a drop with the dialog open, a drop on the scrim. | `qt` |
| Contrast | WCAG ratios of §6.1 from the loaded `Tokens`, in both themes | `qt` |
| Rendering | Xvfb and Mesa, local background styles in light and dark, no network. Targeted pixels (D85): marker colors, a type switched off removes its markers, the ring after a click, the map's color through a frosted card, the dark theme. Screenshots of the main states saved for review. | `gui` |
| Stress | `[stress]` cases for both chain shapes (fetch head with a GUI stage; cache hit finishing on the Network's thread), reselected at random points, run with `ctest --repeat until-fail:200` in GP and G10b | `qt`, run by name |
| Gates | `all_qmllint`, `qml_format`, `qml_plain_text`, the layering and include twins, `no_blocking_calls` | CI |
| Offline and quit | A never-answering transport: the window and the three layers appear, and quitting with a refresh and an update check in flight exits cleanly, with `live_jobs() == 0`. A refusing transport: no request before startup step 3. | `qt` |

- **Async in tests.** Only `drive` and `drive_until` turn the event loop (PD §10.2), and
  completions are ordered by `FakeTransport::complete`.
- **Moved in GP.** `FakeTransport`, the cassettes and `provider_test_support` move from
  `tests/providers` to `tests/support`.
- **Performance is measured, never assumed.** Hidden benchmarks (`"[.][benchmark]"`, run in
  a Release build by name) cover the index against brute force, GeoJSON and payload builds per
  catalog, search at 40,000 keys, and a pick. Frame costs are measured with the prototype's
  method reproduced in G7a and G8: layers, glyph symbols, a type filter change, a theme
  switch, the transcode, frosting. That runs on llvmpipe in the dev container. On real
  hardware, GH1 runs the chart benchmark and GH2 the layer pan/zoom cost, the theme-switch
  stall and frosting. This page records the numbers with the host. No test asserts a
  duration.
- **Coverage.** `view` is under the 90 % gate. `app`, like `providers`, is held to 80 % in
  `coverage-qt`.

---

## 9. Work packages

Sizes are in working days. Each package ends green in CI and is reviewed before merge by the
reviewers listed.

**GP — provider changes for the app.** M (3).
- `SerialQueue` (§3.4). `run_guarded` and the CLI's chain cancel (now `keep` and
  `KeptChain`) move from `src/cli/qt/session.hpp` to providers; the CLI switches to them.
- Cache hits finish on the Network's thread. `detail::from_cache`
  (`src/providers/include/mov/providers/detail/job.hpp:546-561`) still projects on the pool,
  then finishes a `QPromise` from `.then(network, …)`, so a consumer's head is never a pool
  task.
- `CatalogStore::refresh` takes `shared_ptr<const Catalog>` and returns a `RefreshStop` apart
  from the settled result (§4.5).
- The test-support move of §8: `FakeTransport`, the cassettes and `provider_test_support` to
  `tests/support`.
- Root-cause the 6.11.3 `cancelChain` deadlock (`session.hpp:92-103`), and record whether
  rule 2 of §3.4 is enough or a Qt bug report is needed.
- Tests: `[stress]` for both chain shapes and for the queue (posters, clears, cancels and
  stops from several threads); queue order, priority, `TaskStop`, `clear`, `cancel_all`,
  stop token, both `OnDestroy`s, a post during the join, a self-reposting task; a cache hit
  cancelled before its copy (global pool parked); refresh stopped during and after the
  build.
- Reviewers: bryce-lelbach (lead), ben-deane, neckbeard-nate.

**GC — CO-OPS prediction-only stations and `stations --type`.** M (3).
- §5.2: the io parser and merge; the `datums.json` fetch for these stations; the snapshot
  regenerated; refresh time measured.
- CLI: `stations list --type` and the `types` column of the text and CSV outputs (§5.2).
- Tests: parser fixture with name and position; merge cases (a harmonic station in no other
  list is kept, a subordinate one is left out and counted); SC worked example; CLI goldens
  for `list` with no `--type` (every type, predictions included), one type, several types,
  and in each output format; usage errors for an unknown token and for another provider's
  token.
- Reviewers: neckbeard-nate (lead), sean-parent, bryce-lelbach; uncle-bob-martin for the CLI.

**G0 — layers and harness.** M (3).
- `src/view` and `src/app`; the layering, link and include rules with their twins (§3.3).
- `qt_extract_metatypes` and the `QML_FOREIGN` pattern proven on one object type and one value
  type.
- `ui::run_application` with the destruction order; `AppState` (composition only).
- `Clock` and `TimerSource`; the packaged-`proj.db` step in one place (`io`, §3.1).
- `QuickHarness`.
- Tests: layering and include twins; the harness self-test; the skeleton's `tests/ui` stays
  green.
- Reviewers: architecture-clarity-reviewer (lead), jason-turner (CMake), uncle-bob-martin.

**G1 — core geometry.** M (3).
- `PointIndex`, Mercator, `distance`, `initial_bearing`; the CLI switches, with goldens
  checked.
- Benchmarks with a brute-force baseline.
- Reviewers: ben-deane (lead), sean-parent, jason-turner; neckbeard-nate for the benchmark
  claims.

**G2 — requests, station types, GeoJSON.** M (3).
- `core::make_request`, `QueryProblem`, default orders (§4.7); `core::station_types` and the
  type table (§5.2); `io::format_point_features`.
- Tests: GeoJSON goldens and parse-back; every `QueryProblem`; default-order tables;
  `station_types` tables per provider (`STATIC_REQUIRE` where constexpr).
- Reviewers: ben-deane (lead), sean-parent, neckbeard-nate.

**GV — view rules.** M (3).
- `StationRef`, `LayerId`, the types' default visibility, the radius table, `pick`,
  `build_station_payload`, presets, menu rows, palette slots, `resolve_dark`,
  `frosting_enabled`, `watchdog_trips`.
- Tests: §8 `view` rows, apart from settings.
- Reviewers: ben-deane (lead), sean-parent, architecture-clarity-reviewer.

**G3a — design tokens.** M (2.5).
- `Tokens` (replacing `Theme.qml`) with its `dark` and `frosted` inputs; `Appearance` with the
  theme preference, read and written through `SettingsStore` (G5); `TextLabel`, `NumberLabel`,
  `Icon`; the `qml_plain_text` gate.
- Tests: contrast; scheme cases through `Appearance`; gate twin; `Tokens.projectPalette`
  has `view::PaletteSlot::count` colors; `Tokens`' body size equals
  `ui::body_font_pixel_size`, the application font `register_fonts()` sets (G3b), or is
  taken from it.
- The Controls style is chosen by import: the application's QML imports
  `QtQuick.Controls.Basic` (D49, D80), and nothing sets a style at run time. G3b's
  `tests/ui/test_default_font.cpp` pins that a `Text` and a Basic `Label` default to the body
  font; Templates-based controls keep that test true or extend it.
- Reviewers: architecture-clarity-reviewer (lead), uncle-bob-martin.

**G3b — fonts and licenses.** S (2).
- Fonts, `tools/subset_icons.py` and its hook, `register_fonts`, the self-test check, notices
  in the three packages.
- Tests: self-test font check; the package smoke test; the hook's `--check` on a stale
  subset.
- Reviewers: jason-turner (lead: CMake, packaging), neckbeard-nate (script failure modes).

**G4a / G4b / G4c — house controls.** M (3) / M (2.5) / S (1.5).
- The groups of §6.4.
- Text the `qml_plain_text` gate cannot see: the About dialog is a `DialogFrame`, whose
  title is a house label, and tooltips are the house `ToolTip`.
- The harness check (done in G4a, §3.3): it walks the loaded item tree and fails on any
  `QQuickText`/`QQuickTextEdit` whose `textFormat` is not PlainText. It has no
  allow-list; G4b and G4c add none.
- Tests: one harness test per control (the checklist).
- Later: a control's accessible name is enforced per control (a `required` `text` or
  `title`); a harness check that fails on any unnamed interactive node would cover all
  of them at once.
- Reviewers: architecture-clarity-reviewer (lead), uncle-bob-martin.

**G5 — services and messages.** M (3.5).
- `AppServices` complete; settings parse and serialize (in `view`), `SettingsStore`,
  `SettingsWriter`; `NetcdfQueue`; `NotificationListModel` with `ToastSource`; `to_message`.
- Tests: settings rows; queue use; toast rows; messages plain; destruction with a fetch in
  flight.
- Reviewers: architecture-clarity-reviewer (lead), bryce-lelbach, uncle-bob-martin.

**W-K — keychain.** S (2).
- QtKeychain overlay port against `$QT_ROOT_DIR`; `SecretStore`; plain-text fallback (D35);
  the key reaches `Network::set_usgs_key` through the startup's key step (§4.5 step 2).
- Check, per backend, whether a read blocks the calling thread (the macOS keychain may
  prompt). If it does, `SecretStore` runs jobs on its own thread with its own event loop.
- Tests: fallback file with owner-only permissions; no key in any log (PD §8); the timeout
  path.
- Reviewers: jason-turner, neckbeard-nate, bryce-lelbach.

**G6 — catalog layers.** M (4).
- `CatalogStartup` (§4.5), `StationLayers` with the type rows, `MapCamera`, in-view counts,
  `Selection`, background and requested refresh.
- Tests: startup offline; never-answering transport; refresh accepted, kept and cancelled;
  counts per type; selection kept over a swap.
- Measured: frame hitches during a background USGS refresh.
- Reviewers: architecture-clarity-reviewer (lead), bryce-lelbach, uncle-bob-martin.

**G7a — map layers.** M (3.5). Done; as built and measured: §5.1, §5.2, §5.5.
- Sources, style layers and filters, `css()`, sprites (`GlyphSprite`), basemaps per theme with the
  override, tile-cache and client parameters.
- Tests: GUI pixels for markers and type switches; sprite files at DPR 1 and 2 (offscreen,
  `QT_SCALE_FACTOR`); content-addressed reuse.
- Measured: layer cost with and without glyphs; filter change; theme-switch stall; transcode;
  USGS chunking decision.
- Reviewers: architecture-clarity-reviewer (lead), bryce-lelbach, neckbeard-nate.

**G7b — picking and selection.** M (2.5). Done; as built: §5.5.
- `MapPointer`, hover and selection sources and rings, label items, fly-to.
- Tests: tap and hover through the harness against overlapping markers; ring pixel after a
  click.
- Reviewers: architecture-clarity-reviewer (lead), uncle-bob-martin.

**G7c — controls, scale bar, keyboard.** S (2). Done; as built: §5.6.
- §5.6, and the camera remembered in `state/camera` (§4.10).
- Tests: scale-bar values at several zooms and both unit systems; map keys; reset; camera
  remembered.
- Reviewers: architecture-clarity-reviewer (lead), uncle-bob-martin.

**G7d — Mapbox.** S (1.5), after its terms are checked (D81); Esri dropped (D111). Done; as
built: §5.1, with provisional calls P1–P8 for the owner.
- §5.1: the `MapView` recreated for Mapbox.
- Tests: switching to and from Mapbox restores the camera and the layers; the token comes
  from `SecretStore`.
- Reviewers: architecture-clarity-reviewer, neckbeard-nate.

**G8 — frosted cards.** M (3.5).
- `Backdrop`, the card shader, `RenderEnvironment`, the setting.
- The write-back to `styleHints.colorScheme` in `ui/color_scheme` (§6.2):
  `Appearance::set_system_scheme` receives only the platform's answer, never the app's
  own request. Verify per platform what `colorScheme()` reports after writing `Unknown`.
- Tests: rule through `Appearance`; watchdog samples; GUI pixel through a card; "Dark,
  then System, on a light platform resolves light".
- Measured: the frost costs of §2.2 in the app.
- Reviewers: architecture-clarity-reviewer (lead), bryce-lelbach (render thread),
  neckbeard-nate.

**G9 — shell layout.** M (4).
- Top row, brand menu, macOS menu bar, drawer, Data panel, Details frame, toast
  area, shortcuts, first-run card.
- The toast area replaces `tests/ui/qml/ToastListProbe.qml`; its two tests move to
  `tests/ui/test_toast_area.cpp`, and the probe is deleted (done).
- Tests: Tab order across the shell; shortcuts; Data rows bound to `StationLayers`;
  first-run dismissal remembered.
- Reviewers: architecture-clarity-reviewer (lead), uncle-bob-martin.

**G10a — query.** M (2.5).
- `Query` and its state, menus, defaults, presets, units, zone list, `adopt`.
- No network.
- Tests: menus and defaults per provider and station type; `requestEdited` and
  `displayChanged`; `adopt` emits nothing.
- Reviewers: architecture-clarity-reviewer (lead), ben-deane, uncle-bob-martin.

**G10b — selection fetch.** M (3).
- `SelectionFetch` (§4.3).
- Tests: the fetch rows of §8; `[stress]` with `--repeat until-fail`.
- Reviewers: bryce-lelbach (lead), architecture-clarity-reviewer, ben-deane.

**G10c — details.** M (3).
- `Details`, display derivation, `SeriesListModel`, stat tiles, the panel's QML.
- Tests: `state()` per outcome; re-derive without refetch; projection to QML; panel in the
  harness.
- Reviewers: architecture-clarity-reviewer (lead), bryce-lelbach, uncle-bob-martin.

**G11 — search, favorites, recents.** M (2.5).
- Synchronous search time measured first (§4.8).
- Tests: ranking order; favorites cap; syntax-bad entry dropped; unresolved entry kept and
  never written back pruned; recents order and cap. Search is synchronous (§4.8), so there
  is no generation or pending query to test.
- Reviewers: architecture-clarity-reviewer (lead), uncle-bob-martin, bryce-lelbach.

**G12 — settings dialog and release check.** M (3.5). Done; as built: §4.10, §4.11, §5.1.
- Sections:
  - Appearance;
  - Units and time;
  - Map (map style; tile cache size and Clear);
  - Data sources (USGS key; refresh state, last outcome, Refresh now with count and Cancel);
  - Updates;
  - About.
- `ReleaseCheck`.
- Tests: release notes with markup shown as plain text (B23 regression); `NotModified` keeps
  the stored outcome; `CheckSkipped` silent unless requested; first-launch default on; tile
  cache Clear at next start.
- Reviewers: architecture-clarity-reviewer (lead), uncle-bob-martin, neckbeard-nate.

**G13 — add data.** M (4.5).
- `AddData` with its file list model, the drop overlay and routing, detection on the queue
  with per-file progress and Cancel, D55, D74, D83, `ProjectLayerListModel` with its map
  layer, Data rows, search and Details.
- Tests: §8 drop rows; status per kind with `tests/fixtures/io` files; silent add; a folder; a
  read error; Cancel during detection.
- Reviewers: architecture-clarity-reviewer (lead), bryce-lelbach, neckbeard-nate.

**G15 — CLI `fetch --progress`.** S (1).
- Prints "n of m requests" from `fetch::Progress` (D43, D82). It needs nothing from the app,
  so it does not wait for G10.
- Tests: progress lines on standard error only; standard output byte-identical with and
  without the flag; no lines when standard error is not a terminal, unless forced.
- Reviewers: uncle-bob-martin, neckbeard-nate.

**G18 — the Details bar; no Query tab (decisions 118 to 120).** M (4).
- Parameter, Datum and Range pinned in Details (§4.7 "As built (G18)"); the menus as
  `MenuListModel`s with groups from `view` tables and USGS series with no recent data last;
  the Range popover with presets, date fields and `MonthCalendar`; `view::history_table`;
  units and zone as one setting, `DisplaySetting`, with the quick menu on the units line;
  the Query tab and `QueryPanel.qml` removed; house controls `FieldButton`, `MenuField`,
  `DateField`, `MonthCalendar`, `Popover`.
- Tests: each control's checklist; the bar per station kind (CO-OPS datum, a USGS site
  loading, NDBC, a project station, a failed fetch), its keys and names, the popover, the
  quick menu; Settings' units and zone applied at once; `view` tables, civil-time parsing,
  history limits.
- Reviewers: architecture-clarity-reviewer (lead), uncle-bob-martin, bryce-lelbach.

**G16 — phase integration.** M (2.5).
- Screenshot set; benchmark and frame numbers recorded in this page; accessibility sweep;
  manual drag checklist per OS (three files from the file manager, with and without the
  dialog open).
- Reviewers: architecture-clarity-reviewer (lead), neckbeard-nate.

**GH1 — chart benchmark on real hardware (D69), gate before Phase 5.** S (1.5) plus the
owner's runs.
- The chart benchmark is a tracked tool, `tools/bench/chart_bench/`. It measures the application's
  own chart: five series of a year at 1-minute data, zooming, and
  others. Every preset with Qt but the packages' builds it (`MOV_BUILD_CHART_BENCH`).
- The owner runs it natively on one machine per OS, as its README says step by step. A
  95th-percentile frame time above about 33 ms on an integrated GPU swaps the line renderer
  (`docs/chart-design.md` §2.5, C-R).
- Reviewers: neckbeard-nate (lead), jason-turner.

**GH2 — frost and map run on real hardware.** S (0.5) plus the owner's runs, after G7a and
G8.
- On the same machines as GH1, the app's own measurements: frame cost of the station layers
  while panning and zooming, the theme-switch stall (every source re-parsed), and the frost
  costs. The watchdog threshold is checked against the frost numbers.
- Reviewers: neckbeard-nate.

**GM — compare mockup (D59), gate before Phase 5.** S (1.5); owner review.

| WP | Depends on | Size | Wave |
|---|---|---|---|
| GP | — | 3 | 1 |
| G0 | — | 3 | 1 |
| G1 | — | 3 | 1 |
| G2 | — | 3 | 1 |
| G15 | — | 1 | 1 |
| GH1 | — | 1.5 | 1 |
| GM | — | 1.5 | 1 |
| GV | G1, G2 | 3 | 2 |
| GC | G2 | 3 | 2 |
| G3b | G0 | 2 | 2 |
| G5 | G0, GP | 3.5 | 2 |
| W-K | G0 | 2 | 2 |
| G3a | G0, GV, G5 | 2.5 | 3 |
| G6 | G1, G2, GV, G5 | 4 | 3 |
| G4a | G3a | 3 | 4 |
| G7a | G3a, G6 | 3.5 | 4 |
| G10a | G2, GV, G6 | 2.5 | 4 |
| G4b | G4a | 2.5 | 5 |
| G4c | G4a | 1.5 | 5 |
| G7b | G7a | 2.5 | 5 |
| G7c | G4a, G7a | 2 | 5 |
| G7d | G7a, W-K | 1.5 | 5 |
| G8 | G4a, G5 | 3.5 | 5 |
| G10b | GP, G5, G10a | 3 | 5 |
| G9 | G4b, G4c, G6 | 4 | 6 |
| G12 | G4b, G4c, W-K, G6, G7a | 3.5 | 6 |
| GH2 | G7a, G8 | 0.5 | 6 |
| G10c | G9, G10b | 3 | 7 |
| G11 | G7b, G9 | 2.5 | 7 |
| G13 | G7b, G9, G10c, G11 | 4.5 | 8 |
| G18 | G10a, G10c, G12, G13 | 4 | 9 |
| G16 | all | 2.5 | 9 |

**G17, added after the graph was drawn: the network tree.** After G13. The Data panel's
region › network › type tree with its filter and Collapse all (D113), and the remembered
switches (D122). Done; as built: §6.6.

G14 (session seam) of revision 1 is removed (D78).

Each wave depends only on earlier waves. The total is about 82 days of work. The critical
path takes about 28.5 working days:

`G0 (or GP) → G5 → G3a → G4a → G4b → G9 → G10c → G13 → G16` (3 + 3.5 + 2.5 + 3 + 2.5 + 4 + 3 + 4.5 +
2.5)

The fetch path `G5 → G6 → G10a → G10b` finishes at day 16, before G9 does at day 18.5, so it
has slack. Phase 5 starts after the phase-end reviews and the three gates: GH1, GH2 and GM.

---

## 10. Risks

| Risk | Mitigation |
|---|---|
| Every frame number is from llvmpipe | GH1 and GH2 on real hardware; the frost watchdog; D67's renderer fallback |
| `MapLibre.Location 4.0` is unreleased API at a pinned commit | Style parameters are used only in `ui`'s map QML; GUI tests exercise each parameter type, so a port bump that breaks one fails CI |
| Style reloads (theme or basemap switch) re-parse every source | G7a measured one 48–50 ms stall on llvmpipe (§5.2); GH2 on real hardware; theme switches are rare |
| 6.11.3's `cancelChain` hang (QTBUG-151272; root cause found in GP, PD §6.4) | Rule 2 of §3.4, shown sufficient in GP; stress tests in GP and G10b |
| Glyph symbols over 17,000 USGS circles | G7a: about 0.2–0.4 ms a frame at p50 while panning on llvmpipe (§5.2); they start at zoom 9 (D99) |
| Panning with no station layer drawn runs at about 20 frames a second on llvmpipe, the basemap alone included (G7a, §5.2): the render thread's swap takes 36–53 ms | GH2 pans the basemap alone on a GPU; if it is slow there, G7c takes it to the plugin with the bench's controls |
| The map plugin decodes the sprite PNGs on the GUI thread, at each path change and style reload | Three files of a few hundred bytes from the local cache (§3.4); handing it a `QImage` instead is an owner alternative (§11) |
| HiDPI sprites untested (Xvfb is 1×) | Sprites at the window's pixel ratio, as the plugin draws the map; offscreen tests at scale 2; the real-hardware runs (GH1, GH2) include a HiDPI screen |
| Real drags (XDND, Wayland, Finder, Explorer) untested | G16 manual checklist per OS |
| Screen readers unverified | Accessibility tree tested; reader passes in Phase 6 |
| The keychain may block or prompt on the GUI thread | W-K checked each backend (§4.12): Windows and Linux block the calling thread, so every job runs on the keychain thread; `load_usgs_key` ends the startup's key step within 5 s and hands a later key to its sink when it comes (D95) |
| Qt inflates a gzip reply on the GUI thread as `QnamTransport` reads it (G6's bench: the longest dispatch during a gzip USGS refresh, §4.5) | Follow-up, measured first: set `Accept-Encoding: gzip` explicitly so Qt does not inflate, inflate in the pool parse stage with `io::gunzip`, and move the body cap to `gunzip(max_out)`. A/B-measure the hitch with G6's bench before acting |
| The UTF-16 copy of each layer's GeoJSON (`ProviderLayer::geojson`) is transcoded back to UTF-8 by the map | G7a: 0.24–0.27 ms for USGS (§5.2); kept |
| qmllint and `QML_FOREIGN`: a type the lint cannot see makes every access a warning, and the gate is zero warnings | G0 proves the pattern first |
| GC adds about 1,000 `datums.json` requests to each CO-OPS refresh | Measured in GC; refresh is background and once per 30 days |
| D69 forces our own line renderer | Phase 5's chart model and overlays are renderer-agnostic (D67) |

---

## 11. Questions for the owner

D70 settled the three questions of the first revision of this section: the prediction type
holds harmonic stations only; air gap is its own CO-OPS type, and NDBC is split into buoys
and fixed stations; and the CLI lists every type, with a `--type` filter. D98 and D99
settled G7a's first two: the tile cache is 64–2,047 MiB, 1,024 by default, and the glyphs
show from zoom 9. G9's questions were settled by D100 (the minimum window, 960 × 600, and
toasts capped to it), D101 (Help is a menu) and D102 (macOS menu items show their key
equivalents). Replaceable without a decision: the Documentation command opens the
project's GitHub page (`Shell.documentationUrl`, `Shell.projectUrl`) until the user documentation
has a site of its own. Open, from G7a's reviews:

1. **USGS chunking.** USGS's install is at the 100 ms rule on llvmpipe: 5 of 20 idle
   reinstalls went over it, none while panning (§5.2, Measured). G7a defers the call to
   GH2's measurement on real hardware:
   split the USGS source into about 4,000-feature sources installed one per frame if GH2
   measures the install over 100 ms, or drop the rule's remedy. Chunking would not shorten
   a style reload, which re-adds every source in one sync.
2. **Sprite file names.** A sprite's name keys the pixel ratio and the theme in both its
   stem (`usgs-2-dark`) and its hash. The glyph's color, `Tokens.textOnAccent`, is white in
   both themes, so a theme switch writes an identical image under a second name. Naming by
   hash only would drop the theme from the name and share the file, at the cost of the
   readable stem the cleanup of older renderings keys on. Left as is.
3. **Sprites by image, not by file.** The plugin reads and decodes each sprite file on the
   GUI thread (§3.4). Giving it a `QImage` through its C++ API would remove that read, at
   the cost of code outside the declarative `Style`. Not built.
4. **A glyph that sometimes never drew.** *Fixed in G19*, with markers left half-way
   between two themes' colors: one cause. MapLibre fades a glyph in, and changes a paint
   property, over 300 ms, and asks for each frame from the scene graph's render thread.
   Upstream passed that request through the thread's event queue twice. Qt's threaded render
   loop delivers posted events once per window frame, and events posted meanwhile wait for
   the next one, so each request lagged a frame. When the window drew a frame without the
   map (an animation in the shell, which is why G9 brought the bug out), the lag was used
   up, and the last request stayed in the queue of a sleeping thread: a glyph frozen at the
   start of its fade, or a marker between colors, until something drew the window. The
   overlay port now sends the request straight to the GUI thread (port-version 4,
   `portfile.cmake`). Test: "A still map finishes its transitions"
   (`tests/ui/test_map_layers.cpp`).
   A second cause was found in C16, when the test of the glyphs failed once on a busy
   machine: the map reached the glyph zoom before the pool had written the sprites, and its
   tiles stayed without glyphs until they were laid out again. Glyph layers are now hidden until
   their sprite is there (§5.5). Test: "A sprite that comes after its tile is drawn all the
   same".

Follow-ups from G7b's review, no decision needed:

5. **Layer → provider written twice.** Picking maps a catalog layer to its provider's
   payload in `map_pointer.cpp` (`payload_of`), drawing through `style_ids(layer).source`.
   Add the provider to `CatalogLayerInfo` and derive both, so they cannot disagree.
   *Done:* `CatalogLayerInfo::source` (G13) feeds pick, and `style_ids(layer)` derives the
   source id from it (decision 105 cleanup, §5.2 "From the tables").
6. **A second GeoJSON writer.** `StationMark::of` formats the ring's one-point source by
   hand beside `io/geojson.hpp`; build it through `io` instead.
7. **Names and a writable value.** `MapPointer::hovered()` and `MapMarks::hovered` differ
   (the latter leaves out the selected station) under one name; rename the marks
   `hoverMark` and `selectionMark`. `stationMark`'s properties are writable `MEMBER`s, so
   QML could build `{shown: true}` with no station; make them read-only.

Follow-ups from G10c's review, no decision needed:

8. **The chart's display inputs** (before Phase 5). `DetailsPanel` gives the chart slot
   `unitSystem` and `displayZone` from `Query`: a menu row and a menu label, and during a
   re-display the new choice beside the old series. Expose the unit system and zone of the
   `Ready` display from `Details` instead. *Done:* `Details::chart`'s content carries the units
   and zone of the display it is of, and `ChartView` draws it.
9. **Provider colors and glyphs written twice.** `DetailsFrame` copies `ProviderRow`'s
   provider → color switch and adds a provider → glyph ternary. Add
   `Tokens.providerColor(token)` and a glyph sibling, and use them in both. *Done in G13:*
   `Tokens.sourceStyle(token, slot)` gives both, from `Tokens.sourceStyles`.
10. **The header, computed per getter.** `Details::header()` depends only on `Selection`
    and `StationLayers`, yet six getters recompute it (a catalog find and a type scan) on
    each `headerChanged`. Cache one `Header` when the signal fires, or extract a
    `StationHeader`.

Follow-ups from G12's review, no decision needed:

11. **Who writes each setting, and when it applies.** §4.10's key table has no column for
    the setting's writer (the view-model that changes it) nor for when a change applies (at
    once, or at the next start, as the tile cache's size and Clear do). Add "Written by" and
    "Applied" columns and point to them from `SettingsDialog.qml`.
12. **`view` sees `fetch` for one type.** `view/settings.hpp` includes
    `mov/fetch/spec/wire.hpp`, and view links `mov::fetch` publicly, only for
    `fetch::EntityTag` in `UpdateRecord`. Allowed by the layering; a narrower header for the
    tag would keep the rest of the wire types out of view's users.

Follow-ups from G7c's review, no decision needed:

13. **Map behavior in `Main.qml`.** Done (G7d): `StationMap.qml` owns the `MapView`, its
    keys, the flight and the reports.
14. **The scale's measuring contract spans two files.** Partly done (G7d): `StationMap`
    measures, but `Main.qml` still passes it the `scaleBar`, whose room and row it reads.

From G11, for the owner (each built the smallest way; replaceable):

15. **A fly-to that waits.** G11 made a reveal of a catalog station whose provider has no
    layer yet wait for that provider's first install (§5.5) rather than drop it, so a recent
    chosen during the startup flies once its catalog arrives. A station an installed layer
    lacks does not wait. Keeping G7b's behavior (select in place, never fly) is a one-line
    revert in `MapMarks`.
16. **Dropped favorites in the settings toast.** A favorite or recent that does not parse is
    dropped and reported through the settings toast, "Some settings were reset", with the
    dropped entries named. The title fits the other keys better than a list that lost some
    entries; a wording of its own is open.
17. **Favorites and recents with text.** Settled by the owner: favorites first, filtered by
    the text; recents only with an empty field (§4.8). A provider color switch is now
    written a third time (`SearchPanel.qml`), with item 9.

Follow-ups from G11's review, no decision needed:

18. **The provider filter is an index with an in-band "all".** `StationSearch.providerIndex`
    0 means every provider and n means `network_table[n - 1]`; `SearchPanel.qml` writes four
    `MenuRow`s by hand, and `indexes_of` lists the providers by hand too. Generate the menu
    from `providerNames`, and hold the filter as `optional<network index>`, converted once at
    the QML edge. *Done in G13 (decision 109):* `view::SearchScope`, the menu made from
    `scopeNames`.
19. **"Folded by the caller" is not enforced.** `view::search` and `view::SearchEntry` take
    plain strings that must already be folded (`app::fold_for_search`); an unfolded query
    matches nothing. A `FoldedText` type made only by the fold would make the contract a
    type.

From the decision 105 cleanup (2026-12-21), no decision needed:

20. **What a new network still edits outside its tables.** The provider lists are written
    once (`io::CatalogProviders`, `providers::DataProviders`) and the map style, the Data panel,
    search and the selection's fetch are made from them and from the table rows
    (`view::network_table`, `catalog_layer_table`, `station_type_views`,
    `Tokens.sourceStyles`). A network's row in `network_table` names its country and its
    place among that country's networks (`country`, `display_rank`, D113); a second
    region's network brings the Data panel's region level with it. The search's chips and
    Settings' Data sources list the networks in the same order (`view::display_order`),
    without the home region first. The rest is the
    checklist in `adding-a-network.md`, each line
    marked compile-checked, test-checked or unchecked. What stays as it is, and why:
    - **Explicit instantiations** stay one line per provider. An explicit instantiation
      cannot be written over a type list; a macro over the list could, at the cost of a
      macro, or the definitions could move to the headers, at the cost of their includes.
    - **The provider's own query and display** stay written per provider: making them open
      would need a per-provider plug-in interface (a query model, menus and a display
      adapter per provider), a redesign of the query beyond this cleanup.
    - **Sprite names.** The CO-OPS glyph's sprite stem is now its token, `noaa_coops`; the
      four `coops-*` sprites an older build wrote stay in the sprite directory (each under
      1 KB), as no stem cleans another's.

---

## 12. Sync items for other documents

Each is applied when the work package that builds it lands, not with this page.

| Document | Change | WP |
|---|---|---|
| `docs/providers-design.md` §12 (W-K row) and §8 | W-K is S (2) with bryce-lelbach added; it checks per backend whether a keychain read blocks or prompts and, if so, runs `SecretStore` on its own thread. Its `load_usgs_key` is the startup's key step (`app::UsgsKeyStep`, §4.5): it owns the 5 s bound, ends the step within it, and hands a key to `app::UsgsKeySink` whenever it is found, late keys included (decision 95) | W-K |
| `docs/rearchitecture-plan.md` §2.1 | Layout and the dependency line gain `src/view/`; `src/app/` is "view-models (QObject), AppState, settings"; QML registration is `QML_FOREIGN` in `ui`, not `QML_ELEMENT` in `app` | G0 |
| `docs/rearchitecture-plan.md` §2.4 | "built-in clustering" superseded by D64; "decision pending" on basemaps by D3, D61 and D81; layers per station type (D70) | G7a |
| `docs/rearchitecture-plan.md` §2.6, D19 | Left panel is the Data/Query rail (D50); sessions are `.movs` (D57) | G9 |
| `docs/harmonics-engine.md` §9.2 | The "Tides" map layer becomes the tide-prediction station type of §5.2 (D70) | GC |
| `docs/providers-design.md` §5.3 and `src/providers/include/mov/providers/network.hpp:39-42` | "The app sets none": the app sets no deadline, but stops a fetch after a stall of 120 s without progress (§4.3) | G10b |
| `docs/providers-design.md` §6.4, §7 | "Not built (Phase 4)" points to §4.3 and §4.5; the two chain rules of §3.4 | G10b |
| `docs/providers-design.md` §2.1 and the header comment of `cmake/Layering.cmake` | The layer diagram gains `view` | G0 |
| `docs/providers-design.md` §6.5, §6.7 | Cache hits finish on the Network's thread; `refresh` takes `shared_ptr<const>` and exposes the build head (applied in GP) | GP |
| `docs/station-catalog.md` §10, §12 | The CO-OPS build keeps harmonic prediction-only stations; the CO-OPS counts | GC |
| `docs/cli.md` §4 | `stations list` lists every station type, prediction-only CO-OPS stations included, and gains `--type T[,T...]` (tokens of §5.2) and a `types` column in text and CSV (JSON stays a catalog file); §3 gains `fetch --progress` | GC, G15 |
| `docs/packaging.md` Notices, Keep in sync | Font license files | G3b |
| `CLAUDE.md` Build | The `view` layer; the `app` link and include rules; the QML harness; `qml_plain_text`; `tools/subset_icons.py` | G0, G3a, G3b |
| `src/ui/include/mov/ui/startup.hpp:37-39` | The comment on moving `configure_projection_data` is done: the step is `io::use_projection_data_dir_if_present` (§3.1) | G0 |

---

## 13. Review record (revision 1 → 2)

| F | Finding | Resolution |
|---|---|---|
| 1 | `cancelChain` across a pool stage | S3, §3.4 rule 2, §4.3 chain shape; cache hits on the Network's thread (GP); stress tests; root cause in GP |
| 2 | USGS `unwrap()` | Two explicit stages in `pending_`; one stall timer across both (§4.3) |
| 3 | Deterministic stale drop | `stale_dropped()` and `staleDropped` (§4.3) |
| 4 | Progress watcher | Reset at every restart, Cancel and Retry; progress only; mapped only while `Loading` for the current generation (§4.3) |
| 5 | Units and zone | Display derivation with its own generation; raw held as `shared_ptr<const>`; affine stats as scalars (§4.4) |
| 6 | Cancel semantics | Restore `Ready` only if its ref and query match; else `Cancelled` with Retry (§4.3) |
| 7 | Pick handles | QML passes positions; `MapPointer` picks in C++; `StationPayload` and its invariant (§5.2, §5.3) |
| 8 | Toast actions | `ToastSource` with token, withdraw and `QPointer`; fetch errors in the panel only (S9) |
| 9 | Favorites | Syntax on read, resolution per installed catalog, never written back pruned (§4.8) |
| 10 | Settings writer | Quit sequence, `flush()` future, `status()` errors, injectable debounce (§4.10) |
| 11 | Serial queue | `SerialQueue`: stop tokens, priority, `clear`, destructor stated; consumers' rule; per-file progress and Cancel (§3.4, §4.9) |
| 12 | Timeout | Stall timeout (S8); sync rows (§12) |
| 13 | Catalog refresh | Silent background, requested with count and Cancel, keychain bound, the gate's count, `cache_error` and warnings surfaced, build head held (§4.5) |
| 14 | Style reload re-parses | Stated (§2.1, §5.1); measured in G7a; chunking considered |
| 15 | Two chain rules | §3.4 |
| 16 | Watchdog | Render-thread timestamps, render cost, idle gaps discarded, driver info in `sceneGraphInitialized`, invalidation, test samples (§6.5) |
| 17 | Sprites | Content-addressed, temp plus rename, GUI render and pool write, path set in the GUI continuation (§5.5) |
| 18 | Nits | Destruction order (§4.1); no `cancelChain` in destructors; stage check after `then()`; one fetch per turn; settled counts; `partial_sort` and latest-pending; catalogs by `shared_ptr<const>`; never-answering transport and quit test; update-check timeout; zone list on the pool; keychain per backend (W-K); USGS refresh hitches (G6) |
| 19 | Wiring | Wiring table and click walk; `AppState` composition only; `CatalogStartup`; narrow references; `ui::run_application` (§4.1) |
| 20 | Enforceable `app` rule | Link and include rules with twins; anchored module names; Core-only tests; `QML_FOREIGN` reason and `qt_extract_metatypes` (§3.2, §3.3); plan §2.1 sync |
| 21 | Typed QML boundary, zoom | `GeoPoint`, `ViewBox`; style zoom derived in C++ (§5.4) |
| 22 | Pure pick, `MapViewModel` split | `view::pick`; `MapCamera`, `MapPointer`, counts in `StationLayers`, expressions and sprites in the map glue (§4.1, §5.3, §5.5) |
| 23 | `DetailsModel` | `SelectionFetch` extracted; `Details::state()` against the QML projection (§4.4) |
| 24 | Tokens and scheme | Plain inputs bound in `Main.qml`; `resolve_dark` in `view`; `RenderEnvironment`; `css()` in the map glue; fresh engine per test (§6.1, §6.2) |
| 25 | One serial executor | `providers::SerialQueue` with `run_guarded`, shared with the CLI; exception rule (§3.4) |
| 26 | Settings split | `view` parse and serialize; `SettingsStore`; `SettingsWriter`; preferences apart from remembered state (§4.10) |
| 27 | Clock seam | `Clock` and `TimerSource` (§4.11) |
| 28 | Work packages | Graph fixed and acyclic (waves follow dependencies); owners assigned; test-support move in G0; G3, G4, G7, G10 and GH split; Tests lines everywhere; G15 independent; totals recomputed (§9) |
| 29 | Speculative seams | Single `Selection`; no box selection; `nearest_on_ground` deferred to Phase 6; brute-force baseline; search measured before going async |
| 30 | `qml_plain_text` | Exact type names, and `PlainText` required inside the design directory (§3.3) |
| 31 | Nits | Naming (S12); `SecretStore`, `SearchIndex`, `ReleaseCheck`; `PointIndex` with strong units and `Neighbor`; property `active`; radius change and CLI goldens (§5.3); Inter-Bold dropped; `cancel_unfinished` on `QFuture<void>`, reason given (§4.3); CLI's `radians` deleted; transcode measured |
