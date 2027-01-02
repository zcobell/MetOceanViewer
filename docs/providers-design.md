# MetOceanViewer v5 — Phase 3 design: providers and the CLI

Status: **Phase 3 provider track as built** (2026-12-14). Work packages H0 and
P1–P10 and the phase-end review fixes are built. Of the tide track
(`docs/harmonics-engine.md`), H1 and H2 are built and H3–H9 are not, so the tides
provider (§6.10) and the `tides` and `harmonics` commands (§9.1) are design only.

How to read this page:

- §3 (core), §4 (io), §5 (fetch), §6 (providers), §7 (station lists), §9.2 (the CLI's
  execution) and §10 (testing) describe the code as built. Where one of them names
  something not built (the tides provider, the app's startup rules), it says so.
- §8, §9.1, §9.3, §9.4 and §11–§13 are the revision-2 design (2026-10-09: the owner's
  answers, plan §6 decisions 32–35, and the design review of Appendix A), corrected
  where the code was found to differ but not re-derived from it. `docs/cli.md` is the
  CLI's user guide and the reference for its options.
- Appendix B records, per work package, what was built, where it left revision 2, and
  why. Its "§4 says" and "Revision 2" columns quote text the body no longer holds.

Where a header disagrees with this page, the header wins and this page gets fixed.

Inputs:
- `docs/rearchitecture-plan.md` (plan; decisions D1–D47, the Phase 2 open items "OI#")
- `docs/provider-apis.md` (PA; verified 2026-10-06, corrected 2026-10-09; fixtures in
  `docs/provider-apis/`)
- `docs/core-design.md` (CD), `docs/station-netcdf.md` (SN), `docs/v5-extras.md` (EX)
- `docs/harmonics-engine.md` (HE), `docs/harmonics-json.md` (HJ)
- Legacy v4 for behavior only: `libraries/libmetocean/{noaacoops,usgswaterdata,ndbcdata,stationlocations}.cpp`,
  `MetOceanData/`, `MetOceanHWMStats/`

Tags: `B#` plan §1.2 bug, `L#` legacy provider bug (§11.2), `D#` plan decision, `P#` this
page's decisions, `E#` HE decisions. Review findings: `Br#` bryce-lelbach, `Bd#`
ben-deane, `N#` neckbeard-nate (Appendix A). `P1`–`P10`, `H0`–`H9` also name the work
packages of §12; the context says which.

---

## 0. Decisions (summary)

| # | Topic | Decision |
|---|---|---|
| P1 | Layering | One new **Qt-free layer `fetch`** between `io` and `providers`: stages, units and their continuation, retry and origin policies, the sans-IO machine, merging, and the provider error type. Request **vocabulary** goes in **core**; wire formats in both directions go in **io**. `providers` is the Qt Network edge and nothing else. §2. |
| P2 | JSON | nlohmann/json (vcpkg, H0) in `io` only, private, behind an include gate. Every network body passes a nesting-depth pre-scan before the parser sees it; documents are decoded by a SAX reader that builds only what a format reads (§4.2). |
| P3 | Illegal requests | Each provider's request is a variant whose alternatives carry only legal fields: no datum on a met product; no interval on one-minute water level; a half-open **day** range for USGS daily values, whose statistic lives in the daily selector. Max spans are constexpr functions of the alternative. §3. |
| P4 | Wire policy | UTC on the wire. CO-OPS always `units=metric`; USGS and NDBC have no choice. Series leave the provider in the unit and datum delivered (D13). CO-OPS datums are requested natively; only datums CO-OPS serves are offered (D32). §3.6. |
| P5 | USGS daily | Daily values are a `core::DailySeries` (days, samples, meta, statistic), never a `TimeSeries` (D34). SN writes them with `time_basis` and `cell_methods` (minor bump); CSV writes a `date` column in place of `time_utc`; IMEDS refuses them. §3.4, §4.7. |
| P6 | Stages and units | A fetch is one or two **stages** composed in one job (USGS: resolve the series, then fetch it). Within a stage each **unit** (window, NDBC year) is a chain advanced by `next(unit, outcome)`: the next page, the next NDBC fallback, or done. §5.2. |
| P7 | Merging | A unit's parsed result is an `io::Part`: columns of `core::TimeSeries` keyed by quantity, with the empty part as identity and a left-biased union as the combine, folded in plan order. A column whose unit differs is converted exactly to the first part's unit, or the merge fails. §5.4. |
| P8 | Async | `fetch(Request, FetchOptions) -> QFuture<Result<Value>>`, where `Result<V>` is `expected<Fetched<V>, Failure>`; one `QPromise` per fetch, owned by a `Job` on its `Network`'s thread. `QFuture::then` with a context and `QPromise` only (D12). One continuation per future; a future is never shared between consumers. §6. |
| P9 | Cancellation | `cancelChain()` on the future a caller holds reaches the job (verified on Qt 6.11.3, §1.5), and only an unfinished chain is cancelled; the job aborts its exchanges, and parse and merge tasks stop through `core::StopToken`. A per-fetch deadline lives in the machine. §6.4. |
| P10 | Transport | Exchanges are move-only handles owned by the job; destroying one aborts it; each attempt has a fresh id; completions are always delivered queued, never re-entrantly and never after an abort. Redirects only to the same `https` origin, at most 3. §6.2. |
| P11 | Retries and limits | Retry idempotent GETs on 429, 500, 502, 503, 504, inactivity or throughput timeout, refused or closed connections; 4 attempts; `Retry-After` honored; full-jitter backoff. Per-origin concurrency and spacing, a shared cool-down after a 429, interactive work before background work. §5.3. |
| P12 | Partial failure | Strict by default. Lenient (CLI `--partial`, catalog builds): a failed unit, a parse error included, becomes a gap and a `UnitFailed` warning. `NoData` is decided only at the end, when no unit failed; a lenient run in which every unit failed is a failure. §5.6. |
| P13 | Station lists | One versioned JSON catalog per provider, gzipped snapshots compiled in as Qt resources (D44), refreshes in the shared app-data directory. The builder is the CLI (`stations build`). §7. |
| P14 | Startup | No network at startup. The catalog is loaded off-thread; a background refresh runs at most once per launch when the catalog is older than 30 days. |
| P15 | Secrets | `ApiKey` has no format or stream operator. `Network` holds it and attaches it as `X-Api-Key` to USGS-origin requests only. App: QtKeychain, or a plain-text file in app-local data where no keychain backend exists (D35). CLI: `--api-key-file` or `MOV_USGS_API_KEY`. §8. |
| P16 | CLI | Flag-driven, names not indices, ISO 8601 UTC with exclusive end. Exit code from an exhaustive join: 130 > 1 > 4 > 3 > 0. Output is committed only on success. §9. |
| P17 | Tests | Pure tiers driven by events with virtual time; a Qt tier with a `FakeTransport` replaying cassettes (no timing assertions); the real stack against a local server; the one allowed top-level loop is `mov/test/qt_drive.hpp`'s (`drive`, `drive_until`). §10. |
| P18 | Tides | H9 is HE §9.2 with `core::StopToken`, `QtConcurrent::run(QPromise&)` and `fetch::Failure`; `tides predict` goes through it, so H8's `tides predict` lands after H9. §6.10. |

---

## 1. External facts verified for this page (2026-10-09)

PA is the reference; the rows here are new or re-checked, and PA now carries the
corrections. "Live" means a request from the dev host that day; "probe" means the
program of §1.5 built against the pinned Qt 6.11.3.

### 1.1 NOAA CO-OPS

| Fact | Source |
|---|---|
| Data length per request: 1-minute 4 days; 6-minute 1 month; hourly 1 year; high/low 1 year; daily means and daily max/min 10 years; monthly means 200 years. Predictions: `hilo` 10 years, any other interval 1 year. | https://api.tidesandcurrents.noaa.gov/api/prod/ |
| Datums `CRD, IGLD, LWD, MHHW, MHW, MTL, MSL, MLW, MLLW, NAVD, STND`; tide prediction intervals `h, 1, 5, 6, 10, 15, 30, 60, hilo`; met `h` or the 6-minute default; throttling exists, no number published. | same |
| Live: `hourly_height` over 13 months fails "Range Limit Exceeded"; 6-minute predictions over 2 months, hourly over 2 years and `hilo` over 6 years succeed; `predictions` with `datum=NAVD` succeeds. The planner uses the documented limits. | live |
| Predictions: "Harmonic tide prediction stations can provide tide predictions on any available interval. Subordinate tide prediction stations can only provide tide predictions on a high / low interval"; "Subordinate tide prediction stations must use datum=MLLW". | https://api.tidesandcurrents.noaa.gov/api/prod/ (2026-10-09) |
| Live (2026-10-09): `stations.json?type=tidepredictions` lists 3,502 stations, `type` R (harmonic, 1,260) or S (subordinate, 2,242, with `reference_id`). Subordinate 1610367 and 8578240: `interval=6` and `interval=h` give "No Predictions data was found…", `interval=hilo` gives data. Every water-level station with `tidal` true (238) is type R. Of the 315 met stations, 5 are type S and **56 have `tidal` true but are not in the predictions list at all** (8444069: no predictions at any interval). So `tidal` does not say whether predictions exist: the catalog takes the prediction type from the `tidepredictions` list (§3.3). | live |
| `stations.json?type=waterlevels&expand=details,sensors`: 302 stations, `details.established`/`removed`, sensors (`name`, `status`, `sensorID`), 1.3 MB. `type=met`: 315. `expand=datums` does not expand; `products` are website links. `datums.json` values are relative to `STND`; it names `NAVD88`, `DTL`, `GT`, `MN`, `DHQ`, `DLQ` besides the tidal datums; `LAT`/`HAT` are top-level members. | live |
| Live (2026-10-15, P2; bodies in `tests/fixtures/io/coops/`): `air_gap` ignores `datum` and `interval` (identical bodies), and the API page says "Datum is mandatory for water level data products, except Air Gap"; its 21 bridges are listed only by `type=airgap` (sensor `AIR GAP`), in neither the water-level nor the met list. `salinity` records are `s` (salinity) and `g` (specific gravity), not `v`. `conductivity` and `salinity` are the same numbers with `units=english`. `water_level` ignores `interval=h` (hourly is `hourly_height`). `docs/provider-apis/coops_wind.json` is in knots (its 7.0 is 3.6 m/s), so it is not a metric fixture. | live |
| Live (2026-10-15): more refusals. `datum=IGLD` where there is none: "There is no IGLD for the station: 8729840"; no datum: "Wrong Datum: Datum cannot be null or empty ***station=…"; begin after end: "Wrong Date: … The end date should be greater than the begin date"; a bad product name: a **plain-text** body; a transient gateway failure: `{"message": "Network error communicating with endpoint"}`; the metadata API: `{"errorMsg": "Invalid type specified: …"}`; `datums.json` of an unknown or air-gap station: HTTP 200 with `"datums": null`. | live |
| Live (2026-10-15): Great Lakes `datums.json` (9063020 Buffalo) lists only `GL_LWD` (173.5, an IGLD85 height), with no MSL, STND or IGLD, while the data API serves `datum=IGLD` and `STND` there (equal values: the station datum is IGLD85) and refuses MSL and MLLW ("There is no MSL for the station"). So IGLD comes from the list's `greatlakes`, not from `datums.json`. | live |
| Live (2026-10-15): one-minute water level. `type=1minute` lists 257 stations; every water-level station with an active `Tsunami WL` sensor (236) is in it, plus 16 without one. 8771972 (Backup WL, Tsunami WL inactive) serves 1-minute data; 8518979 (in the list) and 8311062 (neither) return "No data was found". Neither rule is exact; P2 takes the sensor (§4.8). | live |
| Live (2026-12-13, P8): **refusals are HTTP 400**, with the same bodies (the recorded refusals of `tests/fixtures/io/coops/` re-recorded byte for byte: a bad station, range, datum, date or product, and the metadata API's `errorMsg`). "No data was found" and "No Predictions data was found" are still HTTP 200. PA §2.2 had 200. A CO-OPS 400 is read for its refusal (decision 40; §4.3, §5.3): the user gets the refusal's `ServiceError`, and `station_or_system` is retried once, as with 200. | live |
| Live (2026-12-13, P8): every response comes with `Content-Encoding: gzip` when asked (Qt asks). Ratios (decompressed / on the wire): `water_level` 6-minute over a month (the longest window) 557 KB / 14.4; `one_minute_water_level` over four days 218 KB / 8.8; `hourly_height` over a year 542 KB / 10.3; 6-minute `predictions` over a month 8.0, over a year 3.3 MB / 8.1; `wind` over a month 607 KB / 9.8; `stations.json` water levels with details and sensors 1.29 MB / 22.3, tide predictions 2.04 MB / 17.1; one `datums.json` 2 KB / 3.1. The largest body a plan asks for is a year of predictions, 3.3 MB, a twentieth of the 64 MiB cap. | live |

### 1.2 USGS Water Data

| Fact | Source |
|---|---|
| Key as `api_key` or `X-Api-Key`; a key allows "more requests per hour"; example `X-RateLimit-Limit: 1000`, `X-RateLimit-Remaining: 998`; over the limit is 429; no keyless numbers, no `Retry-After` documented. | https://api.waterdata.usgs.gov/docs/ogcapi/keys/ |
| Paging by `next` links; `limit` sets the page size. | https://api.waterdata.usgs.gov/docs/ogcapi/ |
| WaterServices "decommissioned in the first quarter of 2027"; post updated 2026-10-02. v4 is frozen (D4). | https://waterdata.usgs.gov/blog/api-waterservices-decom/ |
| Live: `continuous` with `limit=3` returns `next`, no `numberMatched`. `daily` over 36 years returns 13,150 items on one page. No `X-RateLimit-*` on keyless responses; `cache-control: public, max-age=3600`. | live |
| Live: `f=csv` carries no next link (body or `Link` header): paging needs `f=json`. | live |
| Live: `combined-metadata` returns geometry, `id` (32-hex series id), `monitoring_location_id`, `monitoring_location_name`, `parameter_code`, `parameter_name`, `statistic_id`, `computation_identifier`, `begin`, `end`, `primary`, `unit_of_measure`, `time_zone_abbreviation`, `uses_daylight_savings`; `properties=` rejects `time_series_id`. | live; `/collections/combined-metadata/queryables` |
| Live (2026-10-15, P3; bodies in `tests/fixtures/io/usgs/`): `datetime` intervals are closed (`…00:00:00Z/…00:10:00Z` gave 00:00, 00:05, 00:10). With `sortby` only the first page is served (its `offset` link answers 400). Continuous pages follow `cursor` links in time order; a full last page carries an `offset=<limit>` link that re-reads the window (a cycle). Daily values come in feature-id order, not time order. Without `limit` a page has 10 rows. | live |
| Live (2026-10-15): `qualifier` is an array of strings (`["ESTIMATED"]`) or null; `begin`/`end` of a series are RFC 3339 instants; `primary` is "Primary" or null, and several Primary series of one parameter and statistic are common (§4.9). Unfiltered, a site's `combined-metadata` also lists field-measurement rows (UUID ids) and peaks (no statistic); `data_type=Continuous values,Daily values` leaves them out. Units: `ft^3/s`, `ft`, `degC` (combined-metadata) but `ft3/s`, `deg C` (parameter-codes). | live |
| Live (2026-10-16): `sublocation_identifier` and `web_description` tell a site's sensors apart. USGS-02431011 gage height: Headwater, Tailwater, Lock Chamber ("Lock Level"); USGS-01646500 water temperature: a sonde (two Primary epochs, 2013–2019 and 2019 on) and three depths; USGS-12175000: two Primary gage heights without a sublocation, `web_description` "Primary" and "Secondary". In the catalog (map parameters, Primary rows): 113 site-parameters with several sublocation groups (40 with an unnamed one besides), 233 with several Primary epochs in one group; 364 rows have a sublocation, some naming a datum (`NAVD88`, `NAVD 88`). | live |
| Live (2026-10-15): the catalog query (§4.1, D33) returned 29,017 rows of 17,438 sites on one page: 20.2 MB, 2.8 s keyless. 707 rows not Primary, 1,132 without dates, 16 without geometry. Error bodies: an invalid key is HTTP 403 with api.data.gov's shape; OGC 400s say `InvalidQuery` or `InvalidParameterValue`; an unknown collection is 404 `NotFound`. | live |
| Live (2026-12-13, P8): every response comes with `Content-Encoding: gzip` when asked. Ratios (decompressed / on the wire): a month of 5-minute `continuous` values 1.72 MB / 7.0; ten years of `daily` values 644 KB / 5.8; a site's series 30 KB / 9.2; the catalog query over Virginia (bbox) 804 KB / 7.2. A full page (50,000 values) is about 14 MB and the whole catalog 22.4 MB (§4.9), both under the 64 MiB cap. | live |

### 1.3 NDBC

| Fact | Source |
|---|---|
| Finalized months: `/data/stdmet/{Mon}/{id}{m}{yyyy}.txt.gz`, lower-case id, `m` the month digit (`Jan/4100212026.txt.gz`); seen Jan–Jul 2026. | live listings |
| Latest unfinalized month: `/data/stdmet/{Mon}/{id}.txt`, uncompressed, lower-case id, realtime units (`nmi`), 9-filled missing values. `Sep/` empty on 2026-10-09; `Oct/`–`Dec/` empty. | live |
| October's month code is the letter `a`: `Oct/41002a2026.txt.gz` and `Oct/44013a2026.txt.gz` 200, the decimal `Oct/41002102026.txt.gz` and `Oct/44013102026.txt.gz` 404 (P8, 2026-12-13; fixture `tests/fixtures/io/ndbc/41002a2026.txt.gz`). November and December (believed `b`, `c`) were not finalized yet (`Nov/44013b2026.txt.gz` 404, `Nov/44013.txt` the latest month), so their letters stay **unverified**; `tests/io/test_ndbc_live.cpp` checks them once they are. A month was finalized about two weeks after it ended (`Oct/44013a2026.txt.gz` Last-Modified 2026-11-16). | live |
| `realtime2/{ID}.txt`: upper-case id only (lower-case and `.TXT` are 404), newest first, about 45 days, `MM` for missing. Historical `h2025` exists, `h2026` is 404. | live |
| `.txt.gz` files are served `Content-Type: application/x-gzip` with no `Content-Encoding`; three files (2005, 2025, Jan 2026) are each one gzip member, ratios 4.5–6.2, the 2025 year 3.2 MB decompressed. P8 (2026-12-13): 16 files, historical 1970–2025 of six stations and monthly Jan–Oct 2026, are each **one member** with nothing after it; ratios 4.5–6.9, up to 21.2 for a mostly 9-filled 1973 file. The `.txt` files (realtime2, the latest month) and `activestations.xml` come with `Content-Encoding: gzip` when asked: ratios 5.9–7.3. | live; `tests/fixtures/io/ndbc/provenance.txt` |
| `activestations.xml`: 1,354 stations, attributes `id lat lon elev name owner pgm type met currents waterquality dart`; 905 with `met="y"`. | live |
| Live (2026-10-15, P4; files in `tests/fixtures/io/ndbc/`): headers by era, at 41002. 1973–1998 one line `YY MM DD hh WD … BAR … VIS`, two-digit years, no minute; 1999–2004 `YYYY`, no minute (`TIDE` from about 2001); 2005–2006 `YYYY … hh mm`; from 2007 two lines `#YY …` and the units row `#yr mo dy hr mn degT m/s …`. The 2007 historical file's units row says `VIS` `nmi`, 2019's `mi`; monthly files write `MWD` `deg`. | live |
| `activestations.xml` (2026-10-15): 36 ids of four characters and 18 of seven digits besides the five-character ones (accepted: plan decision 38); 48 TAO buoys have no `met`/`currents`/`waterquality`/`dart`; 264 stations no `elev`; 41002 and 42040 have `met="n"` yet serve standard met files; entities `&amp;` and `&quot;` only, no byte above 0x7F. | live |
| `view_text_file.php` for a missing year: HTTP 404 (was 200 on 2026-10-06) with the body "Unable to access data file". `TIDE` is feet above or below MLLW. | live; https://www.ndbc.noaa.gov/faq/measdes.shtml |

### 1.4 Qt documentation (pages are for 6.12; every function used exists in 6.11)

| Fact | Source (https://doc.qt.io/qt-6/) |
|---|---|
| `QNetworkAccessManager` is used only from its own thread. "6 requests are executed in parallel for one host/port" applies to HTTP/1.1; `Http2AllowedAttribute` defaults to true, so HTTPS negotiates HTTP/2 and multiplexes over one connection: the origin gate (§5.3), not Qt, bounds concurrency. Default redirect policy `NoLessSafeRedirectPolicy`. `setTransferTimeout` aborts after a period with no bytes; default 0. | `qnetworkaccessmanager.html`, `qnetworkrequest.html` |
| `cancel()` cancels continuations attached to the future but does not travel upstream. `then(context, f)` runs `f` in the context's thread and cancels if the context dies. `cancelChain()` (6.10) cancels the whole chain but not a nested computation already started. | `qfuture.html` |
| `QPromise::isCanceled()` is a poll; after cancellation `addResult` adds nothing. | `qpromise.html` |
| `QRestAccessManager` adds callbacks and JSON helpers only: not used. | `qrestaccessmanager.html` |
| `setDecompressedSafetyCheckThreshold` (6.2), `setMaximumRedirectsAllowed`, `UserVerifiedRedirectPolicy` exist on `QNetworkRequest`. | `qnetworkrequest.html` |
| vcpkg `qtkeychain-qt6` (0.18.0 at the time of W-K) depends on vcpkg `qtbase` (and `libsecret` on Linux): an overlay port against `$QT_ROOT_DIR` is needed. QtKeychain 0.18.0 (2026-11-10) is BSD-3-Clause. | `microsoft/vcpkg` `ports/qtkeychain-qt6/vcpkg.json`; `frankosterfeld/qtkeychain` release 0.18.0, `COPYING` (checked 2026-12-16) |

### 1.5 Qt 6.11.3 probe (measured)

A throw-away program against `~/Qt/6.11.3/gcc_64` with local `QTcpServer`s:

| Question | Result | Consequence |
|---|---|---|
| Does `cancelChain()` on the end of `promise.future().then(…).then(…)` reach the promise? | **Yes**: the head future and `QPromise::isCanceled()` are true and a `QFutureWatcher` on the head emits `canceled()`. Plain `cancel()` on the continuation does not reach the head. | P9: callers cancel with `cancelChain()` (§6.4). |
| Continuation of a promise that is `finish()`ed **without** a result and not cancelled | The continuation calls `result()` on an empty future: **segfault** inside `QFutureInterface::resultReference`. | The job always `addResult`s before `finish()` unless the promise is cancelled; asserted (§6.3). |
| Do raw headers follow redirects? | **Yes, including to another origin** under the default policy: a 302 from one port to another delivered `X-Api-Key` to the second server. `SameOriginRedirectPolicy` refuses (`InsecureRedirectError`, 11). | P10: `UserVerifiedRedirectPolicy`, same `https` origin only (§6.2). |
| Content-Encoding bomb (32 MiB of zeros, 32 KiB deflated) | Default threshold 10 MiB: refused with error 299 ("Decompression failed: … exceeds the limits specified by QNetworkRequest::decompressedSafetyCheckThreshold()"), empty body; threshold 1 MiB: same; −1: the whole 32 MiB delivered. | The threshold is set to the body cap and error 299 on a reply with `Content-Encoding` maps to `body_too_large`; decompressed bytes are also counted (§6.2). |

---

## 2. Layering

### 2.1 The layers

```text
core   <- io   <- fetch   <- providers   <- view   <- app   <- ui
                               ^
cli -----------------------------  (cli may link core, io, fetch, providers)
Qt-free: core, io, fetch, view   (view and app: docs/gui-design.md §3)
```

| Layer | Phase 3 content | Why here |
|---|---|---|
| `core` | Provider vocabulary (`coops::Product`, `usgs::Request`, `ndbc::StdMet`, codes and ids, max spans), `split`, `DayRange`, `DailySeries`, the USGS parameter-to-quantity table, station capabilities and `offered` | Domain values with invariants, constexpr, `STATIC_REQUIRE`-tested. Plan §2.2 puts `CoopsProduct` in the domain model; io's parsers need the product, so it sits below io. |
| `io` | Wire formats: request targets, response parsers, the station catalog format, the JSON series writer, `gunzip`, the daily outputs | Reuses io's text primitives (`detail::parse_double`, `LineCursor`, `ParseError::make`, `Read<T>`, `ReadContext`), its JSON and gzip, its fuzz harness and 90 % gate. Serializing a request is a format writer like IMEDS. |
| `fetch` (new) | Stages, units and `next`, `Part` merging, `RetryPolicy`, origin policies, the sans-IO `Machine`, `fetch::Error`, `Failure`, `Fetched<T>` | The orchestration rules are where provider code goes wrong. As pure functions over values they are tested exhaustively with virtual time and no event loop, under the 90 % gate. They are neither byte formats nor domain values. |
| `providers` | `Network`, `Transport`, `Job`, the providers, catalogs, the snapshot resource, the update check, the result cache, `describe()` | The Qt edge. |
| `cli` | `metocean-data` | The same providers; `QCoreApplication::exec()` once. |

Rejected: everything Qt-free in `io` (io's contract is pure functions over bytes; the
machine has time, retries and multi-request state); the parsers in `fetch` (io's
`detail` helpers would have to become public); the vocabulary in `providers` (untestable
without Qt, and io could not name a product).

**One exception to "`providers` is the Qt edge": the Mapbox token check** (G7d;
docs/gui-design.md §5.1). `ui::MapboxProbe` sends its one GET through its own
`QNetworkAccessManager`, in ui, beside the map plugin, which sends the same token to the
same API and bypasses `Network` too. `Network` would need a new origin, request spec, wire
parser and plan across four layers for one request whose rules differ from a provider's:
the token travels only in the query string, the reply is decided on its headers (or 4 KiB
of a refusal) and then aborted, and nothing is retried (a 429 must not be sent again on
the user's account). The probe keeps `Network`'s other duties: the app's user agent, one
deadline for the whole check, cancellation (`cancel()`, and its destruction), and no URL
in any message or error value (`fetch::Failure` carries none either). It can move to
`providers` once the map's own traffic has a home there.

### 2.2 CMake and gates

- `cmake/Layering.cmake`: `MOV_LAYERS core io fetch providers view app ui`;
  `MOV_QT_FREE_LAYERS core io fetch view`; `MOV_LAYER_cli_MAY_LINK core io fetch providers`;
  `MOV_LAYER_view_MAY_NOT_LINK providers`; `MOV_LAYER_app_QT_FORBIDDEN` and
  `MOV_LAYER_app_QT_ALLOWED` (docs/gui-design.md §3.3).
  The coverage gate and `qt_free_sources` follow `mov_qt_free_source_dirs`. A layer
  declared without `SOURCES` is header-only (an `INTERFACE` library).
  `tests/cmake/layering` covers the edges.
- `vcpkg.json`: `nlohmann-json`, `zlib`, linked `PRIVATE` into `mov_io`.
- `find_package(Qt6 COMPONENTS Core Concurrent Network …)` under `MOV_ENABLE_QT`;
  `providers` builds in the Qt presets (`PUBLIC` Qt Core and, since GP, Qt Concurrent;
  `PRIVATE` Qt Network), and so does the CLI's Qt edge, `mov_cli_qt` (§9.2); `dev` builds core, io,
  fetch and the Qt-free CLI.
- `coverage-qt` (configure, build, test and workflow presets) is `coverage` with the Qt
  layers, so `providers` and `cli` count toward the 80 % overall; the CI coverage job
  runs it (§10.6).
- **`no_blocking_calls` gate** (`cmake/CheckBlockingCalls.cmake`, with a
  `_rejects_violations` twin over `tests/cmake/blocking_calls/`) over `src/` and
  `tests/`, every layer, comments ignored:
  - nested event loops: `QEventLoop`, `processEvents`, `sendPostedEvents`;
  - synchronous waits: `waitFor[A-Z]…` (`waitForFinished`, `waitForDone`,
    `waitForReadyRead`, `waitForBytesWritten`, `waitForConnected`, …), QTest's `qWait…`,
    `qSleep` and `QTRY_…`; `.wait(`, `.wait_for(`, `.wait_until(`, `.arrive_and_wait(`,
    `.acquire(`, `.try_acquire_for(`, `.try_acquire_until(`;
  - sleeps: `QThread::sleep`/`msleep`/`usleep`, `std::this_thread::sleep_for`/
    `sleep_until`, POSIX and Win32 sleeps;
  - future reads: `.result()`, `.results()`, `.resultAt(`, `.takeResult()` (except in
    `take_finished.hpp`, which reads only a finished future);
  - `QFutureSynchronizer`, `QSemaphore`, `QtConcurrent::blocking…`,
    `QNetworkRequest::SynchronousRequestAttribute`, `Qt::BlockingQueuedConnection`;
  - the std types: `std::future`, `shared_future`, `async`, `promise`, `packaged_task`,
    and as types `std::thread`, `jthread`, `latch`, `barrier`, the semaphores and the
    condition variables;
  - `exec(` outside `src/cli/main.cpp` and the one line of `src/ui/application.cpp` marked
    `// gate: event-loop` (`ui::run_application`'s event loop); it also hits `QSqlQuery::exec`.

  Allowed: everything in `tests/support/include/mov/test/qt_drive.hpp`, the one test
  driver (`mov::test::drive_until(predicate, timeout)`, which rethrows the predicate's
  exceptions after the loop and refuses to nest, and `drive(QFuture<T>, timeout)`,
  §10.2); the line of io's Windows atomic rename marked `// gate: bounded-retry`
  (CD §4.4); the app's keychain-thread join marked `// gate: thread-join` in
  `src/app/keychain_thread.cpp` (docs/gui-design.md §4.12); `std::thread` in io's
  projection test. The GUI render test uses
  `drive_until` instead of `QTest::qWait…`.
- **`no_ignore_ssl_errors` gate** (`cmake/CheckIgnoreSslErrors.cmake`, with a twin):
  `ignoreSslErrors`, `VerifyNone` and `QueryPeer` anywhere under `src/` and `tests/`, no
  exception (the local-server tests use plain HTTP on loopback).
- **`third_party_include_gate`** (`cmake/CheckThirdPartyIncludes.cmake`, with a twin):
  `#include` or `#include_next` of `<nlohmann/…>` only under `src/io/json/`, of
  `<zlib.h>`/`<zconf.h>` only in `src/io/gzip.cpp`. Tests may include them. Unlike the
  netCDF gate it does not require a use. `mov_io` compiles with
  `JSON_USE_IMPLICIT_CONVERSIONS=0`.
- The three gates take `-DMOV_REPO=<root>` and share one line scanner
  (`cmake/SourceScan.cmake`): it masks string and character literals before it removes
  comments, and keeps `;`, brackets and backslashes from joining or splitting lines.
- **`live` label:** `mov_add_test(<name> LIVE [QT] …)` registers one ctest test labeled
  `live` with Catch2's skip exit code (4); every test preset and the coverage run exclude
  the label; `mov::test::require_live_api()` (`mov/test/live.hpp`) skips a test case
  unless `MOV_LIVE_API=1`. A preset's label filter also applies to `-L`, so the live
  tests run by build directory: `MOV_LIVE_API=1 ctest --test-dir build/<preset> -L live`.
  The label's guard test, `live_api_opt_in_guard`, fails without the opt-in, so a run
  that forgot it is red. `tests/live/` checks the plumbing in every preset on the
  `[live-plumbing]` test case only (`live_tests_skip_without_opt_in`: exit code 4 and
  the reason; `live_tests_run_with_opt_in`); the provider checks and `live-api.yml` are
  §10.5's.
- **`StopToken`** is core's (`mov/core/stop_token.hpp`, as `Cancelled` is), so the tide
  engine's prediction can take it; io keeps the name through a using-declaration.

---

## 3. core: provider vocabulary

Built in P1. Headers in `src/core/include/mov/core/provider/` (`coops.hpp`, `usgs.hpp`,
`ndbc.hpp`, `capabilities.hpp`) and `src/core/include/mov/core/` (`windows.hpp`,
`daily_series.hpp`, `enum_set.hpp`). Constexpr where the types allow, regular,
designated initializers. The sketches below follow the headers, which are the contract;
the reasons are in CD §2.13, and what changed from revision 2 in Appendix B, §3.7.

### 3.1 Windows and days

```cpp
namespace mov::core {
/// A positive duration: make(ms) -> optional (nullopt below 1 ms), or of<Count, Duration>()
/// for a constant, which does not compile unless 1 <= Count and it fits int64 ms.
class WindowSpan { /* duration(); <=> */ };

/// The windows of r: [b, b+span), ..., the last cut at r.end(); non-empty, disjoint,
/// ordered, covering r exactly. A constexpr, trivially copyable, random-access view
/// computed on demand (size() in uint64, operator[], iterators; std::ranges::to works).
class Windows;
[[nodiscard]] constexpr Windows split(TimeRange r, WindowSpan span) noexcept;

/// r widened outward to whole multiples of `grain` (floor the begin, ceil the end), so
/// windows split from it by a span that is a multiple of `grain` start and end on the
/// grain. nullopt only on overflow.
[[nodiscard]] constexpr std::optional<TimeRange> aligned(TimeRange r, WindowSpan grain) noexcept;

enum class DayRangeError : std::uint8_t { empty_or_inverted, out_of_range };
/// Half-open local calendar days [first, end): first < end, every day within
/// [earliest_day, latest_day] (year::min() Jan 1 .. year::max() Dec 31); no default
/// (Bd SF13). No instant converts to a day in core (D34).
class DayRange {
 public:
  static constexpr std::chrono::local_days earliest_day, latest_day;
  [[nodiscard]] static constexpr std::expected<DayRange, DayRangeError> make(
      std::chrono::local_days first, std::chrono::local_days end) noexcept;
  [[nodiscard]] constexpr std::chrono::local_days first() const noexcept;
  [[nodiscard]] constexpr std::chrono::local_days end() const noexcept;
  [[nodiscard]] constexpr std::chrono::days size() const noexcept;
  friend constexpr bool operator==(const DayRange&, const DayRange&) = default;
};
}
```

Laws (tested and fuzzed): the windows concatenate to `r`, number `ceil(length / span)`,
and all but the last have length `span`; `split(aligned(r, 1 min), 31 d)` windows begin
and end on minutes; `aligned` refuses only at the ends of the int64 time line.

### 3.2 CO-OPS — `coops.hpp`

```cpp
namespace mov::core::coops {
/// Datums the data API accepts that core can name (D32: only these are offered).
/// CRD and LWD (rivers) are not offered (v4 never did); IGLD is IGLD85.
enum class Datum : std::uint8_t { mhhw, mhw, mtl, msl, mlw, mllw, navd88, stnd, igld85 };
using DatumSet = EnumSet<Datum>;                // likewise ObservedSet, MetSet
[[nodiscard]] constexpr VerticalDatum to_vertical(Datum) noexcept;
[[nodiscard]] constexpr std::optional<Datum> from_vertical(VerticalDatum) noexcept;
[[nodiscard]] constexpr std::string_view wire_token(Datum) noexcept;          // "NAVD", "IGLD", ...

enum class Observed : std::uint8_t { six_minute /*water_level*/, one_minute /*one_minute_water_level*/,
                                     hourly /*hourly_height*/ };
enum class PredictionInterval : std::uint8_t { one, five, six, ten, fifteen, thirty, sixty };  // hilo: v5.x (EX #7)
enum class PairedGrid : std::uint8_t { six_minute, hourly };   // observed with predictions at 6 or "h"
[[nodiscard]] constexpr Observed observed(PairedGrid) noexcept;               // the grid's two halves
[[nodiscard]] constexpr PredictionInterval predicted(PairedGrid) noexcept;

struct ObservedLevel { Observed series; };
struct PredictedLevel { PredictionInterval interval; };
struct ObservedVsPredicted { PairedGrid grid; };
using LevelKind = std::variant<ObservedLevel, PredictedLevel, ObservedVsPredicted>;
struct WaterLevel { LevelKind kind; Required<Datum> datum; };   // no default: leaving it out does not compile

enum class Met : std::uint8_t {
  air_temperature, water_temperature, wind, air_pressure, humidity,   // v4 parity
  conductivity, salinity, visibility                                   // EX #1, droppable
};
enum class MetInterval : std::uint8_t { six_minute, hourly };
struct Meteorological { Met product; Required<MetInterval> interval; };
struct AirGap {};                     // EX #1: no datum, no interval (P2: the API ignores both)
using Product = std::variant<WaterLevel, Meteorological, AirGap>;   // not default-constructible

struct Request { StationId<provider::Coops> station; TimeRange range; Product product; /* == */ };

/// Documented maxima (§1.1); a paired product takes the smaller: 1-minute 4 d;
/// 6-minute 31 d (the live error text, PA §2.1); hourly and non-hilo predictions 365 d.
[[nodiscard]] constexpr WindowSpan max_window(const Product&) noexcept;
/// The grain windows are aligned to: 1 min for every product (S8).
inline constexpr WindowSpan grain = WindowSpan::of<1, std::chrono::minutes>();

enum class Shape : std::uint8_t { series, observed_vs_predicted, wind };
[[nodiscard]] constexpr Shape shape(const Product&) noexcept;
}
```

P2 confirmed `air_gap` and `salinity` with recorded bodies: air gap takes neither a
datum nor an interval, so it became its own alternative `AirGap` (P2 review); salinity
is `s` in PSU. `daily_mean`, `monthly_mean`, `high_low` and `hilo` are not alternatives
(EX #7); each would be one enumerator, one span row and a fixture. `hilo` also needs
`datum=MLLW` at subordinate stations (the API page, §1.1).

### 3.3 Capabilities and `offered` (Bd SF12, SF14)

```cpp
namespace mov::core {
namespace coops {
/// From the type=tidepredictions list: R (harmonic) any_interval, S (subordinate)
/// hilo_only, absent none. Not the station's `tidal` flag (§1.1).
enum class Predictions : std::uint8_t { none, hilo_only, any_interval };
enum class NotOffered : std::uint8_t { product, interval, predictions, datum };
}
namespace usgs {
enum class NotOffered : std::uint8_t { parameter, statistic, series };
}
template <Provider P> struct Capabilities;

template <> struct Capabilities<provider::Coops> {
  coops::ObservedSet observed;                     // from the water-level sensor
  coops::MetSet met;                               // from sensors with status 1
  bool air_gap = false;                            // an AIR GAP sensor with status 1
  coops::Predictions predictions = coops::Predictions::none;
  std::optional<DatumTable> datums;                // nullopt: datums.json failed or had no MSL
  coops::DatumSet datums_offered;                  // datums.json names ∩ coops::Datum
};
template <> struct Capabilities<provider::Usgs> {
  usgs::SeriesSet series;                          // catalog: the map filter's series (D33)
};
template <> struct Capabilities<provider::Ndbc> {
  StationText owner, program, platform_type;
  std::optional<Length> elevation;
};

/// Whether the station's catalog entry offers the request: one check for the CLI and
/// the app's picker. CO-OPS: the level kind (product, interval, predictions; hilo_only
/// is `interval`), then the datum (`serves`); met needs the sensor. USGS:
/// by parameter, parameter then statistic (00011 for continuous, a daily one for
/// daily); by id, series then the collection of its statistic.
[[nodiscard]] constexpr std::expected<void, coops::NotOffered> offered(const Capabilities<provider::Coops>&, const coops::Product&) noexcept;
[[nodiscard]] std::expected<void, usgs::NotOffered> offered(const Capabilities<provider::Usgs>&, const usgs::Request&);
}
```

- `great_lakes` is not stored: what it gated (IGLD and no tidal predictions) is stated
  directly by `datums_offered` and `predictions`.
- `GaugeStation<P>` loses its `datums` member (P1): a USGS or NDBC station has no datum
  table, and the default table ("knows only MSL") claimed knowledge it did not have. The
  CO-OPS table lives in `Capabilities<Coops>` as an `optional`.
- The CO-OPS catalog step therefore also reads `stations.json?type=tidepredictions`
  (§7) for each station's prediction type; P2 parses it, P5a stores `predictions` as
  its token.

### 3.4 USGS — `usgs.hpp`, `daily_series.hpp`

```cpp
namespace mov::core::usgs {
enum class CodeError : std::uint8_t { wrong_length, invalid_character };
class ParameterCode { /* 5 ASCII digits, make(); view(); <=> */ };
class StatisticId   { /* 5 ASCII digits; static constexpr instantaneous(), mean(), minimum(), maximum() */ };
class TimeSeriesId  { /* 32 lower-case hex */ };
enum class Collection : std::uint8_t { continuous, daily };
[[nodiscard]] constexpr Collection collection_of(const StatisticId&) noexcept;   // 00011: continuous

class Sublocation    { /* USGS's sublocation_identifier: non-empty UTF-8, <= 128 B */ };
struct ByParameter      { ParameterCode parameter; std::optional<Sublocation> sublocation; };  // 00011
struct DailyByParameter { ParameterCode parameter; StatisticId statistic;
                          std::optional<Sublocation> sublocation; };
struct ByTimeSeries     { TimeSeriesId id; };

struct Continuous { StationId<provider::Usgs> station; std::variant<ByParameter, ByTimeSeries> series; TimeRange range; };
struct Daily      { StationId<provider::Usgs> station; std::variant<DailyByParameter, ByTimeSeries> series; DayRange days; };
using Request = std::variant<Continuous, Daily>;

/// One series of a site: catalog row (Capabilities<Usgs>), picker row, resolution input.
struct SeriesInfo { TimeSeriesId id; ParameterCode parameter; StatisticId statistic;
                    std::string parameter_name; bool primary; std::optional<Unit> unit;
                    ValidRange validity;                       // advisory
                    std::optional<Sublocation> sublocation; std::string description; };
/// A logical series (decision 37): the Primary epochs of one key, stitched in time.
struct SeriesKey { ParameterCode parameter; StatisticId statistic;
                   std::optional<Sublocation> sublocation; /* <=> */ };
/// A site's series: sorted, unique by id (the one invariant); make -> expected<SeriesSet,
/// DuplicateSeriesId>; find(id); keys(); epochs(key) by validity begin (unknown first),
/// then id. Epochs may overlap.
class SeriesSet;
/// The map's group: the one whose data reach latest.
[[nodiscard]] std::optional<SeriesKey> map_default(const SeriesSet&, const ParameterCode&,
                                                   const StatisticId&);

/// Resolution (stage 1, §5.2) over the site's series. Resolved<C> holds the key and the
/// epochs that meet the request, each an Epoch<C>{series(), range()} with its sub-range,
/// in precedence order (the epoch begun last first); both take core's CoreKey, so only
/// resolve makes them.
using ResolveError = std::variant<NoSeries, WrongCollection, AmbiguousSeries /*keys*/>;
template <class C> class Epoch;      // C: Continuous (TimeRange) or Daily (DayRange)
template <class C> class Resolved;
[[nodiscard]] std::expected<Resolved<Continuous>, ResolveError> resolve(const Continuous&, const SeriesSet&);
[[nodiscard]] std::expected<Resolved<Daily>, ResolveError> resolve(const Daily&, const SeriesSet&);

/// 1000 d (the server refuses > 1100 d); daily values have no limit (36 years seen).
[[nodiscard]] constexpr WindowSpan max_window(const Continuous&) noexcept;
inline constexpr WindowSpan grain = WindowSpan::of<1, std::chrono::seconds>();

/// 00060 discharge; 00065 water_level, datum stnd (the site's gage datum); 62620
/// water_level navd88; 62619 water_level ngvd29; and since P3 (checked against
/// parameter-codes) 00010 water_temperature, 00020 air_temperature, 00035 wind_speed,
/// 00036 wind_direction.
struct QuantityMapping { Quantity quantity; std::optional<VerticalDatum> datum; };
[[nodiscard]] constexpr std::optional<QuantityMapping> registry_quantity(const ParameterCode&) noexcept;
/// The registry quantity, else the generic "usgs_<code>".
[[nodiscard]] QuantityId quantity_of(const ParameterCode&);
}

namespace mov::core {
/// Values of a station's local calendar days (D34): not instants, so not a TimeSeries.
/// Days strictly increasing; one sample per day; no zone conversion ever applies.
class DailySeries {
 public:
  [[nodiscard]] static std::expected<DailySeries, ConstructionError> make(
      SeriesMeta meta, std::vector<std::chrono::local_days> days, std::vector<Sample> samples,
      usgs::StatisticId statistic);
  // meta(), days(), samples(), statistic() — const& views, && deleted; ==
};
}
```

- Resolution **always** runs (Bd B2), also for `ByTimeSeries`: it supplies the unit,
  name and statistic, and proves the id belongs to the collection; the station is
  proved by the query (`monitoring_location_id`). `ByParameter` with no Primary epoch,
  or none meeting the range, is `NoSeries` (the fetch's `NoData`).
- **Epochs and sublocations (decision 37, P3 review).** USGS starts a new series id for
  the same parameter, statistic and sublocation from time to time and marks each
  Primary; epochs overlap. A by-parameter request resolves to the logical series of its
  key and all of its Primary epochs that meet the range, each fetched over its own
  sub-range (the request within the epoch's validity, a day wider at a known end:
  validity is advisory, its days are UTC days) and stitched. **Overlap rule:** the
  later-begun epoch wins; `Resolved` lists the epochs in that precedence order, the
  plan fetches and folds them in that order (§5.2), and the left-biased union of
  `io::Part` (and of the daily merge) keeps the earlier part's rows, so the rule needs
  no code of its own. Without a named sublocation the request means the group without
  one if the site has it, else the site's only group, else `AmbiguousSeries` with the
  candidate keys (the picker offers them, labeled with the sublocation and
  `web_description`). `ByTimeSeries` is one epoch over the whole range, Primary or not.
- The statistic of a continuous request is `00011` by construction; a daily request by
  parameter must name a daily statistic (00011 is `wrong_collection`).

### 3.5 NDBC — `ndbc.hpp`

```cpp
namespace mov::core::ndbc {
struct StdMet { StationId<provider::Ndbc> station; TimeRange range; };   // every column; the caller picks
enum class FileKind : std::uint8_t { historical, monthly, monthly_latest, realtime };
/// The rank on equal times (§5.4): historical 0, monthly 1, monthly_latest 2, realtime 3;
/// the lower rank's row wins. Explicit, not the enumerator order.
[[nodiscard]] constexpr std::uint8_t precedence(FileKind) noexcept;
inline constexpr WindowSpan grain = WindowSpan::of<1, std::chrono::minutes>();
}
```

### 3.6 Units, datums, time

- **Units (D13).** Parsers set `SeriesMeta::unit` from what the server says: CO-OPS
  metric; USGS `unit_of_measure` through an alias table in io (`ft^3/s` → cfs, `ft` →
  foot, `deg C` → celsius; otherwise `parse_unit`, else an `OtherUnit` with
  `unrecognized_unit`); NDBC from the header's units row, else NDBC's documented units
  (`VIS` `nmi`, `TIDE` feet; §4.4). No provider converts; English output is
  `core::convert` at the edge. The affine `Temperature` value type stays deferred (no
  single-temperature consumer in Phase 3).
- **Datums.** CO-OPS: requested natively; the offered set is `datums_offered` (D32: no
  NGVD29, no client-side shift). USGS: `registry_quantity`. NDBC `TIDE`: MLLW per NDBC's
  measurement descriptions, confirmed in P4 (§1.3). Harmonics: HE §5.
- **OI 12** (a `DatumTable` that carries its station) **stays open for Phase 6**:
  Phase 3 shifts no provider series client-side, and the model-vs-observed work is
  where a station-bound table may be needed.

---

## 4. io: wire formats

Built in P2–P5b. io holds what the app sends and how it reads the answers, as pure
functions over values: nothing here encodes a URL, opens a socket or knows the HTTP
status. The headers are the contract, down to every error code and warning subject;
this section says where each thing lives and states the rules that span headers. Why
each rule is what it is, and what revision 2 had instead, is Appendix B §4.8–§4.12.

| Header (`src/io/include/mov/io/`) | Contents |
|---|---|
| `wire/origin_table.hpp` | `Origin`, `OriginRow`, `origin_table`, `row_of`, `base`, `host_name`, `takes_usgs_key` |
| `wire/origin.hpp` | `QueryParam`, `PathSegment`, `SegmentError`, `Composed`, `Verbatim`, `LinkError`, `Target`, `origin_of` |
| `wire/service.hpp` | `ServiceErrc`, `ServiceError`, `NoData`, `Payload`, `BodyClass`, `is_service_refusal` |
| `wire/body.hpp` | `check_json_depth`, `max_json_depth`, `sniff_markup` |
| `wire/coops.hpp` | CO-OPS targets, body classification, `read_data`, the station-list and datums parsers |
| `wire/coops_catalog.hpp` | `merge_station_lists`, `with_datums` |
| `wire/usgs.hpp` | USGS targets, `unit_of_measure`, body classification, the page readers |
| `wire/ndbc.hpp` | NDBC file targets, `read_stdmet`, `parse_stdmet`, `read_active_stations` |
| `wire/github.hpp` | `latest_release_target`, `parse_latest_release` |
| `gzip.hpp` | `gunzip`, `has_gzip_magic`, `gunzip_error` |
| `part.hpp` | `Part`, `combine`, `fold`, `fold_daily`, `clip` (§5.4) |
| `station_catalog.hpp` | the catalog model, reader and writer, and the load and refresh rules |
| `series_json.hpp`, `daily_at_station.hpp`, `export_format.hpp` | the series JSON writer; the daily writers' input; `accepts_daily` |

The headers under `detail/` are io's own: `json.hpp` (the JSON reader, §4.2),
`coops_json.hpp`, `usgs_json.hpp`, `xml_scan.hpp` (the XML scanner, §4.5), `ndbc_xml.hpp`,
`json_write.hpp` and `station_catalog_text.hpp`. Only `src/io/json/` includes nlohmann
and only `src/io/gzip.cpp` includes zlib (§2.2).

### 4.1 Origins and targets

| `Origin` | `base(origin)` | A 404 | A 400 |
|---|---|---|---|
| `coops_data`, `coops_metadata` | `https://api.tidesandcurrents.noaa.gov` | `fail` | `read_body` |
| `usgs` | `https://api.waterdata.usgs.gov` | `fail` | `fail` |
| `ndbc` | `https://www.ndbc.noaa.gov` | `absent` | `fail` |
| `github` | `https://api.github.com` | `fail` | `fail` |

Everything that differs between origins is in the origin's row of `origin_table`: these columns,
its name in messages, the host's limits (§5.3) and the service's update interval (§6.5). The rest
of the app reads the row, so a new origin is its enumerator, its name in `is_last` and its row;
static_asserts beside the table check it. The two CO-OPS origins share a host, so their rows must
have the same limits.

Every origin is https: a row with another base does not compile.

`Target = variant<Composed, Verbatim>` is what one exchange asks for.

- **`Composed{origin, path, segments, query}`** is a request the app composes: an
  absolute path, segments after it, and `QueryParam{name, value}`s, unencoded and in a
  fixed order, so a recorded exchange matches byte for byte. The Qt edge
  percent-encodes it (`mov/providers/url.hpp`). `,`, `:` and `/` stay as they are in
  the path and the query. A `PathSegment` is one name: a `/` in it is sent as `%2F`, so an id
  that may hold one (`SU37/63`) goes there and never into `path`. `PathSegment::make` refuses an
  empty text (`SegmentError::empty`) and `.` and `..` (`dots`), which mean a place in the path;
  `%2E` is three characters and is sent as `%252E`. A space is `%20` everywhere, never `+`, and
  bytes that are not UTF-8 are encoded as they are.
- **`Verbatim`** is a link the server handed out (a USGS page's `next`), sent as
  received. `Verbatim::make(origin, pinned_path, url) -> expected<Verbatim, LinkError>`
  accepts only `base(origin)` followed by exactly `pinned_path`, so a page can send
  the client neither elsewhere nor to another collection (N B1). The query is the
  server's, kept byte for byte.

| `LinkError` | The link |
|---|---|
| `too_long` | is longer than `Verbatim::max_bytes` (8192) |
| `bad_character` | holds a byte outside RFC 3986's URI characters, a `#`, `[` or `]`, or a `%` without two hexadecimal digits |
| `other_origin` | is not `base(origin)` then `/`: another scheme, host or port, or user information |
| `other_path` | has a path other than the pinned one |

A page reader reports a refused link as `FormatError{refused_link}`, whose subject is
the reason's token (`to_token`) and the link.

**Windows.** A window is half-open and the CO-OPS and USGS ranges are closed, so a
target sends the whole units the window holds: the first at or after its begin and the
last before its end. Adjacent windows share no sample (L1), and a daily range ends a
day earlier than v4 asked (L6). A window that holds no whole unit, or leaves the years
0000–9999, is a `TargetError`.

| Function | Request |
|---|---|
| `coops::targets(station, product, window) -> expected<WindowTargets, TargetError>` | `/api/prod/datagetter` with, in this order, `product`, `application=MetOceanViewer`, `station`, `begin_date`, `end_date` (whole minutes, `yyyyMMdd HH:mm`), `datum` (water levels only), `interval` (when not the default), `time_zone=gmt`, `units=metric`, `format=json`. `WindowTargets` is `SingleTarget{series, target}` or, for observed versus predicted, `PairTargets{pair, observed, predicted}`. `TargetErrc`: `no_whole_minute`, `outside_four_digit_years` |
| `coops::station_list_target(StationList)` | `/mdapi/prod/webapi/stations.json` with `type=waterlevels`, `met`, `airgap` or `tidepredictions`, and `expand=details,sensors` for all but the last |
| `coops::datums_target(station)` | `/mdapi/prod/webapi/stations/<id>/datums.json?units=metric` |
| `usgs::resolve_target(Continuous)`, `resolve_target(Daily)` | `combined-metadata`: `monitoring_location_id`; then `parameter_code` and `statistic_id` (00011 for continuous), or `id`; `properties`, `skipGeometry=true`. The sublocation is never filtered on the server: the rows of every sublocation say whether the choice is ambiguous |
| `usgs::site_series_target(station)` | `combined-metadata`: `monitoring_location_id` and `data_type=Continuous values,Daily values`, which leaves out the field-measurement and peak rows (§6.6) |
| `usgs::catalog_target()` | `combined-metadata`: `parameter_code=00060,00065,62620,62619` (`map_parameters`, D33), `statistic_id=00011`, `properties` with the monitoring location's id and name; geometry kept |
| `usgs::data_target(Epoch<Continuous>, TimeRange)` | `continuous`: `time_series_id` (the epoch's id, decision 37), `datetime` (whole seconds, `yyyy-mm-ddThh:mm:ssZ/…`), `properties=time,value,approval_status,qualifier`, `skipGeometry=true`. No `sortby`: with it the API serves only the first page. `TargetErrc`: `no_whole_second`, `outside_four_digit_years` |
| `usgs::data_target(Epoch<Daily>, DayRange)` | `daily`: the same, with `datetime` the first and the last day (`yyyy-mm-dd/…`) |
| `ndbc::file_target(station, File) -> expected<Composed, TargetError>` | the table below, no query. `TargetErrc`: `year_out_of_range`, `month_out_of_range` |
| `ndbc::active_stations_target()` | `/activestations.xml` |
| `github::latest_release_target()` | `/repos/zcobell/MetOceanViewer/releases/latest`, no query |

Every USGS request goes to `/ogcapi/v1/collections/<collection>/items`
(`items_path(Endpoint)`, also the path its `next` links are pinned to) and ends with
`limit=50000` (`page_rows`, the API's maximum) and `f=json` (CSV has no next link).
fetch asserts that its own page size is io's.

**CO-OPS series.** `series_of(product)` turns a core product into `Single{Series}` or
`Pair{grid, datum}`; a pair's two exchanges are `pair.observed()` and
`pair.predicted()`, so they cannot disagree on the grid or the datum (L10).

| `Series` | `product=` | `datum=` | `interval=` |
|---|---|---|---|
| `Observation` | `water_level` (six-minute), `one_minute_water_level`, `hourly_height` | the datum's wire token | none: the interval is the product |
| `Prediction` | `predictions` | the datum's wire token | `1`, `5`, `10`, `15`, `30`, `h` (60 minutes); none for 6 minutes, the default |
| `Meteorological` | `air_temperature`, `water_temperature`, `wind`, `air_pressure`, `humidity`, `conductivity`, `salinity`, `visibility` | none | `h` for hourly; none for six-minute |
| `AirGap` | `air_gap` | none | none: the API ignores both (§1.1) |

**NDBC files.** `File = variant<Historical, Monthly, LatestMonth, Realtime>`;
`kind(File)` gives the `core::ndbc::FileKind` the parser takes. The id is lower-case
in the first three paths and upper-case in `realtime2`, the only spelling each
directory serves (§1.3). fetch maps its `Source` to a `File` (§5.2).

| `File` | Path |
|---|---|
| `Historical{year}` | `/data/historical/stdmet/{id}h{yyyy}.txt.gz` |
| `Monthly{year_month, MonthSpelling}` | `/data/stdmet/{Mon}/{id}{m}{yyyy}.txt.gz`; `{m}` from `month_code`: `1`–`9`, then `a`–`c` (`letter`) or `10`–`12` (`decimal`) |
| `LatestMonth{month}` | `/data/stdmet/{Mon}/{id}.txt` |
| `Realtime{}` | `/data/realtime2/{ID}.txt` |

### 4.2 Body checks and the JSON reader

A body passes these checks before a parser reads its data:

- **Depth pre-scan** (N S3): `check_json_depth(body, max_depth = 16)` counts `[` and
  `{` nesting outside strings in one pass; deeper is `ParseError{too_large}` at the
  bracket that went too deep, before the JSON parser sees the text. The parser and the
  reader hold state per open level, so the depth bounds that memory. The deepest real
  document is 5.
- **Content sniff:** `sniff_markup(origin, body, content_type)` gives
  `ServiceError{unexpected_content}`, with the `Content-Type` as its text, when the
  body's first byte that is not white space is `<` (a maintenance or captive-portal
  page). The CO-OPS and USGS classifiers and `read_stdmet` apply it.
- **gzip by magic** (N S5): `read_stdmet` inflates a body that starts with `1f 8b`
  (`has_gzip_magic`), whatever its URL or `Content-Type` says; anything else is text.
  `gunzip(compressed, max_out, stop) -> expected<string, GunzipError>` is strict: the
  input is exactly one member, and a second member (`extra_member`) or any other
  trailing byte (`trailing_bytes`) is an error, not ignored. The other `GzipErrc` are
  `not_gzip`, `corrupt`, `truncated` and `too_large` (one byte past `max_out`); a stop
  is `Cancelled`. `gunzip_error` maps a failure to `io::Error`: `too_large`, else
  `ParseError{bad_gzip}` with the compressed offset as its column.

**The JSON reader** (`detail::json::parse`) is nlohmann's lexer and parser driving a
SAX handler of io's own. Every JSON reader of io goes through it, so they share these
rules. The first three apply before the parse starts:

1. A leading UTF-8 byte order mark is skipped (offsets stay the body's).
2. An empty or blank body is `empty_input`; one over `ctx.limits.max_text_bytes`, or
   nested past `max_json_depth`, is `too_large`.
3. A NUL byte anywhere is `not_json` (nlohmann's lexer would take it for the end of
   the input).
4. A syntax error is `not_json` where the parser stopped; a number past a double is
   `out_of_range`.
5. A `Keep` schema names what a format reads. Only that is built; every other value
   is lexed and skipped. A kept member that its object repeats is `bad_member`. A kept
   array past its `max_elements` is `too_large`.
6. The one large array of a body is streamed (`Field::streamed`): each element is
   built, handed to the reader's `OnElement` and dropped.
7. `ctx.stop` is polled every 4096 SAX events (`Cancelled`).

A built value knows the byte offset where it starts, so every error has a line and a
column. `ParseOptions` lets a classifier stop after a body's first top-level member.

### 4.3 Readers

A provider body has **one entry point**, which classifies it and then parses a
payload, so no caller parses a body it has not classified:

```cpp
read_x(body, content_type, /* what was asked for */, const ReadContext& ctx)
    -> std::expected<std::variant<Read<T>, /* NoData, */ ServiceError>, io::Error>
```

A `ServiceError` is the service's refusal in its own words (`origin`, `code`, and a
text trimmed and cut to 120 bytes on a UTF-8 boundary); `NoData` is the service saying
it has nothing, which is not a refusal; an `io::Error` is a body the reader could not
read. Limits (`ctx.limits`) are checked before allocation. Text a warning or an error
carries from a body is raw server text: the edge escapes it (§6.9).

| Reader | Returns |
|---|---|
| `coops::classify_body(api, body, content_type)` | `BodyClass = variant<Payload, NoData, ServiceError>` |
| `coops::read_refusal(api, body, content_type)` | `optional<ServiceError>`: the refusal an HTTP 400 states |
| `coops::read_data(body, content_type, series, ctx)` | `DataReply = variant<Read<Part>, NoData, ServiceError>` |
| `coops::parse_stations(body, ctx)` | `Read<vector<StationRecord>>` |
| `coops::parse_prediction_stations(body, ctx)` | `Read<vector<PredictionStation>>` |
| `coops::parse_datums(body, ctx)` | `Read<StationDatums>` |
| `usgs::classify_body(body, content_type, ctx)` | `Classified = variant<Payload, ServiceError>` |
| `usgs::classify_error(body, content_type, ctx)` | `ServiceError`: the refusal a 4xx body states |
| `usgs::read_continuous(body, content_type, Epoch<Continuous>, ctx)` | `Reply<ContinuousPage>` |
| `usgs::read_daily(body, content_type, Epoch<Daily>, ctx)` | `Reply<DailyPage>` |
| `usgs::read_series(body, content_type, ctx)` | `Reply<SeriesPage>` |
| `usgs::read_catalog(body, content_type, ctx)` | `Reply<CatalogPage>` |
| `ndbc::read_stdmet(bytes, content_type, kind, ctx)` | `StdMetReply = variant<Read<Part>, ServiceError>` (§4.4) |
| `ndbc::read_active_stations(text, ctx)` | `Read<vector<StationRecord>>` (§4.5) |
| `github::parse_latest_release(body, ctx)` | `Read<ReleaseInfo>` (§6.8) |

`usgs::Reply<Page>` is `variant<Read<Page>, ServiceError>`. The CO-OPS metadata
parsers take a payload: fetch classifies a metadata body first (`classify_body` with
`Api::metadata`). The GitHub body has no classification step.

**CO-OPS classification.** A refusal comes with HTTP 400 and "no data" with HTTP 200
(§1.1). The envelopes are the data API's `{"error": {"message": …}}`, the metadata
API's `{"errorMsg": …}`, and plain text for a bad product name. The message decides,
in this order:

| Message contains | Result |
|---|---|
| "No data was found", "No Predictions data was found" | `NoData` |
| "Range Limit Exceeded" | `range_exceeded` (a planner bug) |
| "The station is not a valid station or there is system error" | `station_or_system`: a bad id or a passing outage, retried once (§5.3) |
| "Wrong Datum", "supported Datum values", "There is no … for the station" | `datum_unavailable` |
| "Wrong Date", "Wrong Product", "Invalid type specified" | `invalid_parameter` |
| anything else | `unknown` |

A gateway's lone `{"message": …}` is `gateway`, a transient failure. Markup is
`unexpected_content`. Every other body, JSON that does not parse included, is a
`Payload`, for its parser to locate the error.

`read_refusal` reads the body of a 400 (decision 40). It returns `classify_body`'s
`ServiceError` only when that is the service's own refusal (`is_service_refusal`: an
`error` or `errorMsg` envelope with a message, or plain text a rule matches). For
anything else (data, `NoData`, the gateway's message, markup, an envelope without a
message, JSON that does not parse) it returns nullopt, and fetch reports the status
(§5.3).

**CO-OPS data.** The envelope is `{"metadata": …, "data": […]}`, or
`{"predictions": […]}`. A record's `t` is exactly `yyyy-MM-dd HH:mm` (UTC). Each value
is a JSON string; `""` is a Missing sample. The series go into an `io::Part`, one
column per quantity:

| Product | Member | Column (unit) |
|---|---|---|
| observed water levels | `v` | `water_level` (m, the datum asked for) |
| predictions | `v` | `water_level_prediction` (m, the datum asked for) |
| `air_temperature`, `water_temperature` | `v` | the same name (degC) |
| `air_pressure` | `v` | `air_pressure` (hPa) |
| `humidity` | `v` | `relative_humidity` (percent) |
| `visibility` | `v` | `visibility` (km) |
| `conductivity` | `v` | `conductivity` (mS/cm) |
| `wind` | `s`, `d`, `g` | `wind_speed` (m/s), `wind_direction` (degree), `wind_gust` (m/s) |
| `salinity` | `s` | `salinity` (PSU, the unit `1`); the specific gravity `g` is ignored |
| `air_gap` | `v` | `air_gap` (m, no datum) |

Wind is one record and three columns on one time axis (L5). Records out of strictly
increasing time are put in order once, with one `times_reordered`,
`duplicate_times_dropped` or `conflicting_duplicate_times` about the product (subject
`coops:<product>`); a duplicate conflicts when any column differs.

| Warning | Subject | Counts |
|---|---|---|
| `suspect_samples_kept` | `coops:f` | records with a nonzero quality flag, kept |
| `provisional_samples` | `coops:q` | records whose `q` is `p` |

**CO-OPS station lists and datums.** `parse_stations` reads the water-level, met and
air-gap lists into `StationRecord{station, observed, met, air_gap, datums}`. Validity
is `details.established` and `details.removed`; `""` or null is unknown and ongoing
(L9: no 2050). Capabilities come from the sensors whose `status` is 1, by a pinned
name table:

| Sensor | Offers |
|---|---|
| `Acoustic WL`, `Microwave WL`, `Pressure WL`, `SAE WL`, `Backup WL` | six-minute and hourly water level |
| `Tsunami WL` | one-minute water level |
| `Wind`, `Air Temperature`, `Water Temperature`, `Barometric Pressure`, `Relative Humidity`, `Visibility` | that met product |
| `Conductivity` | conductivity and salinity |
| `AIR GAP` | air gap |
| `site`, `Rain Fall`, `ANALOG SENSOR 1`, `ANALOG SENSOR 2` | nothing |

Any other name is an `unknown_sensor` warning. `datums` is `{IGLD85}` at a Great Lakes
station (`greatlakes` true), whose `datums.json` does not name the datum it serves
(§1.1), and empty elsewhere. A station that cannot be a record is left out and counted:
`station_skipped`, one warning per reason (`id`, `name`, `position`, `dates`,
`sensors`, `member`). A station's sensor list holds at most 256 sensors.

`parse_prediction_stations` reads the tide-prediction list into
`PredictionStation{id, PredictionType}`: type `R` is `harmonic`, `S` is `subordinate`.
Ids that are not CO-OPS station ids and other types are skipped and counted (`id`,
`type`).

`parse_datums` reads `datums.json` into `StationDatums{offered, table}`:

- `units` must be "meters", else `FormatError{noncanonical_unit}`.
- Names map by a pinned table: MHHW, MHW, MTL, MSL, MLW, MLLW, NAVD88, STND, IGLD and
  IGLD85, and NGVD29, which enters the table and is never offered (D32).
- DTL, the ranges (GT, MN, DHQ, DLQ) and the low water datums (LWD, GL_LWD, CRD) are
  skipped; any other name is a `datum_unknown` warning; a row whose value is null is
  skipped.
- `table` is nullopt when MSL is not listed (Great Lakes stations, and air-gap
  stations' `"datums": null`). That is not an error.
- Conflicting rows and non-finite heights are `FormatError{inconsistent_metadata}`.

`merge_station_lists(CatalogLists)` makes the catalog's entries from the four lists,
and `with_datums(entry, StationDatums)` adds a station's `datums.json`. Both are pure,
so the CLI's `stations build` and the app's refresh share them (§6.7). A station in
several lists is one entry: the union of its capabilities, the first record's name and
position (water level, then met, then air gap), the join of its validity ranges, and
its predictions from the tide-prediction list (harmonic `any_interval`, subordinate
`hilo_only`, absent `none`). A harmonic station of that list that is in no other list is
an entry too (D70, GC): the list's name and position, only `predictions: any_interval`,
and its `datums.json` fetched like a gauge's. A subordinate one is left out. A station
that offers nothing is left out (D6). The warnings are one `station_lists_disagree` and
`station_skipped` `no_active_sensor` and `subordinate_only`, each with its count.

**USGS classification.** There is no `NoData`: an empty page is a page.
`classify_body` returns the refusal when the body is markup or its first member is
`error` or `code`, else a `Payload`. `classify_error` reads the refusal a body states:

| Body | Result |
|---|---|
| api.data.gov `{"error": {"code", "message"}}`, code `API_KEY_INVALID`, `API_KEY_MISSING`, `API_KEY_DISABLED`, `API_KEY_UNAUTHORIZED` or `API_KEY_UNVERIFIED` | `api_key_invalid` |
| the same shape, any other code | `unknown` |
| OGC `{"code", "type", "description"}`, a description saying "time envelope is too large" | `range_exceeded` (a planner bug) |
| OGC, code `InvalidParameterValue` or `InvalidQuery` | `invalid_parameter` |
| OGC, anything else (`NotFound`, a server error) | `unknown` |
| markup | `unexpected_content` |
| any other body | `unknown`, with the body's own text |

Classifying by the first member is a choice: an OGC error that put `type` first is read
as a page, which its reader refuses (`bad_member`).

**USGS pages.** Bodies are GeoJSON FeatureCollections. A data reader takes one
`core::usgs::Epoch` (decision 37), which gives the series its metadata: quantity
`quantity_of(parameter)`, label the parameter name, the epoch's unit, the registry's
datum, and for daily values the statistic.

| Page | Holds | Order |
|---|---|---|
| `ContinuousPage{values, paging}` | a `core::TimeSeries`; `extent()` is its first and last time | times out of order are put in order and reported (L8; subject `usgs:continuous`) |
| `DailyPage{values, paging}` | a `core::DailySeries` of the epoch's statistic; no extent | the API serves days by feature id, so they are sorted without a warning; a repeated day keeps the first and warns (subject `usgs:daily`) |
| `SeriesPage{series, paging}` | `core::usgs::SeriesInfo` rows | as served |
| `CatalogPage{rows, paging}` | `SiteSeries{station, name, location, series}` rows | as served |

Each value feature's `properties`:

- `time`: an RFC 3339 instant (`core::parse_rfc3339`) on `continuous`, a date
  (`core::parse_date`, the site's local day; D34) on `daily`.
- `value`: a JSON string; `null` or `""` is a Missing sample.
- `approval_status`: "Provisional" samples count as `provisional_samples` (subject
  `usgs:approval_status`).
- `qualifier`: null, a string, or an array of at most 256 strings. Each counts as
  `qualified_samples` with the qualifier as subject, for at most 16 distinct texts a
  page; the rest go under `...`. fetch sums the pages' warnings by code and subject
  without applying the cap again.

`numberReturned`, when present, must equal the number of features (`count_mismatch`).

**Paging.** `Paging{features, next}`, where `NextPage = variant<NoNext, Next{link},
OffsetEcho{link}>`. Every link is checked by `Verbatim::make` against the page's
endpoint first (`refused_link`). A link with `offset` and no `cursor` is an
`OffsetEcho` only when its `offset` and `limit` both equal the page's features; any
other such link is `FormatError{unexpected_link}`. Every other link is a `Next`. The
API adds an offset echo to every full last page of a cursor chain, and followed from a
later page it re-reads the window (a cycle), so fetch follows one only from a chain's
first page (§5.2).

**Series rows.** `read_series` and `read_catalog` read `combined-metadata` rows:

- `primary` is true only for "Primary".
- `begin` and `end` are RFC 3339 instants, stored as the UTC days they fall on.
  Validity is advisory: dates that do not parse, or an end before the begin, keep the
  row with an unknown validity and count `validity_ignored`.
- `unit_of_measure(text)` maps the USGS spellings core does not know (`ft^3/s`,
  `m^3/s`, `ft/sec`, `m3/sec`, `Deg`) by a pinned alias table and passes the rest to
  `core::parse_unit`.
- A row that cannot be a series is left out and counted: `series_skipped`, subject
  `id`, `parameter`, `statistic`, `sublocation` or `member`, and for the catalog
  `station`, `name` or `position`.
- A catalog row's geometry is a GeoJSON Point `[lon, lat]`; a row with null geometry
  is skipped (`position`).

Grouping rows into sites is the catalog build's (§6.7); grouping epochs into logical
series is `core::usgs::SeriesSet`'s (§3.4).

**`Part`** is the merge unit (§5.4). It lives in io (`mov/io/part.hpp`: `Part`,
`ColumnKey`, `combine`, `fold`, `DropTally`, `MergeError`) because the parsers build
parts; fetch re-exports the names. A part's columns are `core::TimeSeries`, keyed by
each series' own quantity (`Part::insert`), so a key cannot disagree with its series.
`insert` of a quantity the part already has is `DuplicateColumn`.

### 4.4 NDBC standard met

`read_stdmet(bytes, content_type, kind, ctx)` is the entry point for a body as
received: inflated when it is gzip (§4.2), sniffed for markup, then `parse_stdmet`.
The text, inflated or not, is at most `min(ctx.limits.max_text_bytes,
max_stdmet_bytes)` (64 MiB); more is `too_large`. A missing file is HTTP 404, which
fetch handles before any body is read (§5.3).

`parse_stdmet(text, kind, ctx)` reads one file by its own header (L14):

- **Header.** The first non-blank line: `YY` or `YYYY` (a leading `#` dropped), `MM`,
  `DD`, `hh`, then `mm` when the file has minutes, then the data columns. A second
  line whose first token starts with `#` is the units row, with as many tokens. No
  such time columns is `missing_header`, which is also what the drifting-buoy layout
  and the CGI wrapper's error body give (L15).
- **Columns** by token, never by position (L13), with the old names `WD` (`WDIR`) and
  `BAR` (`PRES`); the table below. Any other token is skipped (`skipped_variable`,
  subject the token). A quantity named twice is `FormatError{duplicate_quantity}`.
- **Units** from the units row, each of its column's kind, else
  `FormatError{noncanonical_unit}` (subject `<column> <unit>`); a unit of the right
  kind is kept as written. Without a units row (files before 2007) the units are those
  of NDBC's measurement descriptions, whatever the file kind.
- **Time.** UTC. A two-digit year is 19YY; without a minute column the minute is 0.
- **Missing values.** `MM` in any column; otherwise the column's 9-filled value,
  matched by value (`99`, `99.0` and `99.00` alike). Each 9-filled value masked counts
  as `legacy_sentinel_masked` (subject `ndbc:<token as written>`); `MM` is not
  counted. Anything else that is not a number is a `ParseError` (v4 read `MM` as 0.0;
  L12).
- **Comments.** Lines after the header that start with `#` are skipped and counted
  (`header_line_skipped`).
- **Order.** A `realtime2` file is written newest first: when its times never
  increase, the stable sort of `normalize` puts it in order (rows of one time stay in
  file order) and no reorder is reported. Every other file goes through `normalize` as it
  is, so only true faults are reported, about `ndbc:<kind>`. Of rows with one time the
  first in the file is kept (plan decision 30.3).
- **Result.** Every recognized column is in the part, all-Missing ones included; a
  header without rows gives empty columns. `ctx.stop` is polled every 4096 rows.

| Token | Quantity | Default unit | 9-filled value |
|---|---|---|---|
| `WDIR` (`WD`) | `wind_direction` | degT | 999 |
| `WSPD` | `wind_speed` | m/s | 99 |
| `GST` | `wind_gust` | m/s | 99 |
| `WVHT` | `wave_height` | m | 99 |
| `DPD` | `wave_period_dominant` | sec | 99 |
| `APD` | `wave_period_average` | sec | 99 |
| `MWD` | `wave_direction` | degT | 999 |
| `PRES` (`BAR`) | `air_pressure` | hPa | 9999 only: 999.0 hPa is a real pressure (L12) |
| `ATMP` | `air_temperature` | degC | 999 |
| `WTMP` | `water_temperature` | degC | 999 |
| `DEWP` | `dew_point` | degC | 999 |
| `VIS` | `visibility` | nmi | 99 |
| `TIDE` | `water_level`, datum MLLW | ft | 99 |
| `PTDY` | generic `pressure_tendency` | hPa | none |

`stdmet_tokens()` and `stdmet_quantity(token)` give the table to callers.

### 4.5 `activestations.xml`

**The scanner.** `detail::xml::Scanner` (`detail/xml_scan.hpp`, which has the exact grammar)
reads the XML of every network that sends any. It is a pull scanner of a strict subset, not an XML
parser, so it stays in io, Qt-free and fuzzed (D21). `next()` gives one event at a time: `Start` (name and
attributes), `End`, `Text` (not for white space alone) and `Finished`; `skip()` goes past the
element of the last `Start`. It accepts an optional
byte order mark and XML declaration (version 1.0, encoding UTF-8), comments, nested elements,
text, and quoted attribute values, with the five predefined entities and character references.
It refuses everything else with `ParseError{corrupt_record}` at its place: a DTD, and with it
every other entity; CDATA; a processing instruction; a namespace; invalid UTF-8; a literal tab,
CR or LF in an attribute value, which XML would normalize. Deeper than 16 elements, more than 64
attributes on one, or a text over the body cap (64 MiB) is `too_large`. The error of a body that
was cut short says that the text ends there. Whatever the scanner
accepts, `QXmlStreamReader` reads the same way: a `qt` test checks it (§10.4).

`read_active_stations(text, ctx)` takes from it only one `stations` element of empty `station`
elements; text, another element or nesting is `corrupt_record` too, so a format change fails
closed and the live job notices.

Stations are read by attribute name into `StationRecord{station, caps, feeds}`;
unknown attributes are ignored.

- `station`: id, name and position as listed. The list has no dates, so validity is
  unknown and ongoing.
- `caps`: `owner`, `pgm` (program), `type` (platform) and `elev` (meters above mean
  sea level).
- `feeds`: `Feeds{met, currents, water_quality, dart}`, each `optional<bool>`, nullopt
  where the element has no such attribute. A flag is the list's word only: 41002 and
  42040 had `met="n"` and served standard met files (§1.3).

A station is left out and counted by reason (`station_skipped`): `id`, `duplicate`,
`position`, `elevation`, `text` (a name, owner, program or type that is not station
text) or `feeds` (a flag other than `y` or `n`). The texts are the server's with the
references decoded (`&lt;b&gt;` is `<b>`): the UI renders them as plain text. A
station costs 16 of `ctx.limits.max_elements`.

### 4.6 Station catalog — `station_catalog.hpp`

`docs/station-catalog.md` is the format's specification (`metoceanviewer-stations`
1.0), with `docs/schemas/station-catalog-v1.schema.json`; this section lists io's
interface to it.

**Model.** `StationCatalog = variant<CoopsCatalog, UsgsCatalog, NdbcCatalog>`.
`Catalog<P>` is built only by `Catalog<P>::make(header, entries)`, which sorts by id
and fails `DuplicateStation` for a repeated one, so a catalog with a repeated station
cannot exist and `find(id)` is a binary search over the table loaded once (B25).
`CatalogHeader{generated, sources}`; `CatalogEntry<P>{station, caps}`.

| Function | Does |
|---|---|
| `parse_station_catalog(text, now, ctx)` | reads a catalog's text. The order of checks is the spec's §8.3, so a file gives the same error every time |
| `read_station_catalog(path, now, ctx)` | the same on a file. Blocking: call it from a worker |
| `parse_station_snapshot(compressed, ctx)` | reads a compiled-in snapshot: one gzip member inflated under `max_snapshot_bytes` (16 MiB), then the catalog reader without the clock check (D44) |
| `catalog_of<P>(Read<StationCatalog>)` | the catalog of `P`, or `FormatError{wrong_provider}` |
| `format_station_catalog(catalog)` | the canonical text: one station per line sorted by id, numbers rounded (positions to 1e-6 degrees, heights to 1e-4 m). The same catalog always gives the same bytes |
| `write_station_catalog(path, catalog)` | that text, written atomically |

Rules a caller meets:

- **The clock is a parameter.** `generated` more than a day after `now`
  (`catalog_clock_tolerance`) is `FormatError{future_dated}` (N S7), so the reader
  stays pure. A snapshot is part of the program and is not checked against any clock.
- **Our own format is strict.** A bad id, an id `StationId<P>::make` would rewrite, a
  duplicate id and an unknown member or token are errors. In a file of a newer minor
  version unknown members and tokens are ignored and counted
  (`newer_content_ignored`, after `minor_newer`).
- **Round trip.** The reader rounds positions and heights to the writer's grid, so
  `parse(format(c)) == c` for every catalog the reader returns (`fuzz_station_catalog`).

**Load and refresh rules** are pure functions beside the type; `CatalogStore` applies
them (§6.7, §7).

| Function | Rule |
|---|---|
| `choose_catalog(snapshot, cache)` | the cache when it was generated strictly later than the snapshot, else the snapshot |
| `is_stale(header, now)` | generated more than `catalog_max_age` (30 days) before `now` |
| `accept_refresh(current, refreshed)` | the refreshed catalog when it was generated strictly later (else `NotNewer`) and has at least half as many stations, rounded up (else `TooFewStations`) |

### 4.7 Series outputs

**Series JSON** (`series_json.hpp`; EX #6) is format `metoceanviewer-series` 1.0,
specified in `docs/series-json.md` with `docs/schemas/series-v1.schema.json`. It is
write-only. `format_series_json` and `write_series_json` take a `core::StationTable`
(with optional `ColumnSublocation`s) or daily values. A station is one line and holds
its `time` axis once; a series holds its `value` array, and `status` only when it has a
Dry sample. The file writer streams in 64 KiB chunks and checks its `StopToken` between
them and before the rename. A label or unit text that is not UTF-8 or holds a NUL is
`FormatError{bad_encoding}`, before anything is written.

**Daily values (D34)** travel as `DailyAtStation{station, data, sublocation}`
(`daily_at_station.hpp`): a `FileStation`, a `core::DailySeries` and the USGS
sublocation (decision 37), which a `DailySeries` does not carry. Each writer has an
overload over `span<const DailyAtStation>`:

| Format | Daily values |
|---|---|
| Station netCDF | `validate_station_netcdf` and `write_station_netcdf(path, stations, options, now, stop)` write a daily file of format version 1.1 (SN §16): `time` at 00:00 of each day with `time_basis = "local_calendar_day"` and `time_bnds`; one data variable with `cell_methods = "time: <method>"` and `usgs_statistic_id`. `read_daily_station_netcdf` returns `DailyStationFile{stations, origin}` |
| CSV | `format_csv`, `write_csv`: `date` in place of `time_utc`, and `statistic` and `sublocation` after `datum` |
| Series JSON | `date` in place of `time`, and the series' `sublocation` and `statistic` after `datum` |
| IMEDS | none: the overloads are `= delete`, because an IMEDS row is an instant |

- **One kind of time per reader.** `read_station_netcdf` refuses a daily file and
  `read_daily_station_netcdf` a file of instants, both with
  `FormatError{unsupported_cadence}`. A day that is not 00:00 is `time_not_midnight`.
- **Statistics.** `daily_cell_method(StatisticId) -> optional<CellMethod>` maps 00001
  maximum, 00002 minimum, 00003 mean, 00006 sum, 00007 mode, 00008 median and 00009
  standard_deviation. The netCDF writer refuses every other code
  (`unsupported_statistic`): a daily file without `cell_methods` would read as point
  values.
- **Choosing a format at run time.** `accepts_daily(ExportFormat)` is false for IMEDS
  only. A caller that picks the format at run time (the CLI's `--format`) asks it
  before it fetches and reports `unsupported_cadence`.

**Warning codes** of provider responses (`WarningCode`, `warning.hpp`):
`provisional_samples`, `unknown_sensor`, `station_skipped`, `qualified_samples`,
`series_skipped`, `validity_ignored`; of the catalog, `newer_content_ignored` and
`station_lists_disagree`. The JSON readers' `ParseErrc` are `not_json` and
`bad_member`; a gzip body that does not inflate is `bad_gzip`.

---

## 5. fetch: stages, units, policies, machine

`src/fetch/` (namespace `mov::fetch`) is the Qt-free orchestration layer: pure
functions and value-type state machines, with no bytes, clock or threads inside. The
tests drive it with scripted events in virtual time (§10.1); the providers' `Job`
(§6.3) and the CLI run the same code. The headers are the contract and this section is
the map. Where the build differs from revision 2, and why: Appendix B, §5.7.

| Header (`src/fetch/include/mov/fetch/`) | Holds |
|---|---|
| `origin.hpp` | `Origin` (io's) and `every_origin`, from its table |
| `policy.hpp` | `TransportErrc`, `Verdict`, the three `classify` overloads, `reads_body`, `KeyPresence`, `Priority`, `Host`, `host_of`, `every_host`, `HostPolicy`, `policy(Host, KeyPresence)` (§5.3) |
| `retry.hpp` | `Jitter`, `RetryPolicy`, `backoff`, `retry_after`, `parse_http_date`, `format_imf_fixdate` (§5.3) |
| `limits.hpp` | `ExchangeLimits`, `ThroughputCheck` (§5.3) |
| `gate.hpp` | `OriginGate`, `JobId`, `Ticket`, `Admit` (§5.3) |
| `error.hpp` | `Error`, `Failure`, `UnitLabel`, `Warning`, `Stats`, `Trail`, `Fetched<T>`, `lost_units` (§5.1) |
| `steps.hpp` | the ids, `Response`, the events and steps, `FetchSpec`, `Options` (§5.2, §5.5) |
| `machine.hpp`, `then.hpp` | `Machine<S>`, one stage; `Then<S1, Bind, S2>`, two stages as one machine (§5.5) |
| `paging.hpp` | `max_pages`, `PageGuard`, `PageSummary` (§5.2) |
| `part.hpp` | io's `Part`, `combine`, `fold` and `clip` under fetch's names; `lift_merge` (§5.4) |
| `plan/{coops,usgs,ndbc}.hpp` | each provider's units and their successors, without targets or parsers |
| `spec/wire.hpp`, `spec/plan.hpp` | `WireSpec`, `WireRequest`, `Body`, `EntityTag`; `OneStage`, `TwoStages`, `SpecByTarget`, `SpecByMerge` (§5.2) |
| `spec/{coops,usgs,ndbc,catalog,github}.hpp` | the stages the jobs run (§5.2) |
| `spec/finish.hpp`, `spec/series.hpp` | the folds the specs share; `series_of`, a fetched value as plain series |
| `estimate.hpp` | `estimated_samples`, the CLI's memory bound (§9.2) |
| `describe.hpp` | `describe`, `printable` (§6.9) |

### 5.1 Errors, labels, results

Values only (`error.hpp`); `describe()` turns them into text at the edge (§6.9).

**`Error`** is fetch's alternatives followed by every alternative of `io::Error`
(`FileError`, `ParseError`, `NcError`, `FormatError`, `Cancelled`), `static_assert`ed
distinct. So `lift_io(io::Error)` is a total visit, `as_io(Error)` is its inverse, and
there is one `Cancelled`.

| Alternative | Means |
|---|---|
| `TransportError{code, origin}` | the exchange failed below HTTP, after its retries |
| `HttpError{status, origin}` | a status the exchange cannot use, after its retries; also a CO-OPS 400 whose body states no refusal (§5.3) |
| `RateLimited{origin, retry_after}` | the origin kept answering 429, or said the same in a 200's body (`ServiceError::rate_limited`, which `refused` maps), or asked for a wait longer than `max_retry_after`, this fetch or another; `retry_after` is what it said, or what is left of a pause that another was told of |
| `ServiceError` | the service's own refusal, in a 200 or a CO-OPS 400: io's (`mov/io/wire/service.hpp`), with `ServiceErrc` |
| `NoData` | every unit came back without data and none failed, or a USGS request matched no series (§5.6). Not `io::wire::NoData`, one body's "no data", which a spec turns into an `Absent` slot |
| `AmbiguousSeries{candidates}`, `WrongCollection{requested}`, `DuplicateSeries{id}` | USGS resolution (§3.4) |
| `DeadlineExceeded` | the fetch's deadline passed |
| `Unalignable{range}` | the range cannot be widened to the provider's grain (only at the ends of the time line) |
| `UnsupportedRange{TimeRange or DayRange}` | a window or file whose dates the service cannot spell |
| `UnknownSeries{key}` | a plain gauge's plan does not know a series that the catalog offers (a catalog of another version) |
| `PagingError{rule, page}` | a page broke a paging rule (§5.2); `page` is 1-based |
| `UnitWithoutExchanges`, `UnitLimit{max}`, `ClockOutOfRange{time}` | a spec gave a unit no target; the plan grew past `Options::max_units`; the start's `now` or the deadline is beyond ±10,000 years |
| `TaskFailed`, `OutOfMemory` | a parse or merge task threw: `bad_alloc` is `OutOfMemory`, anything else `TaskFailed` (a bug, since an input's faults are values) |
| `UnitMismatch`, `MetaMismatch` | the merge failed (§5.4): io's |

**Unit labels** say which unit something happened to:
`UnitLabel = variant<Window{range}, DayWindow{days}, Page{window, index}, NdbcFile,
Resolution{page}, CatalogPart{index}, DatumsPart{index}, LatestRelease>`, with `NdbcFile =
variant<HistoricalFile{year}, MonthlyFile{year, month}, LatestMonthFile{year, month},
RealtimeFile{year}>`. Page and part indices start at 0. A failed fetch is
`Failure{Error error; optional<UnitLabel> unit}`; the unit is absent when no single
unit caused it.

**Warnings.** `Warning = variant<io::Warning, FetchWarning>`:

| `FetchWarning` | Means |
|---|---|
| `UnitFailed{unit, error}` | a lenient fetch left this unit out |
| `ChainStopped{unit, error}` | a lenient fetch kept this unit's data, but a paging rule ended its chain: the pages after it are missing |
| `PartlyAbsent{unit, slot}` | one exchange of the unit was absent while another had data, which is kept (a CO-OPS pair: slot 0 observed, 1 predicted) |
| `Retried{unit, attempts}` | one of the unit's exchanges succeeded after `attempts` sends |
| `CooledDown{origin, for_}` | the origin answered 429, or had no requests left, and was paused (milliseconds) |
| `FellBack{from, to}` | an absent unit was followed by a unit of another label (NDBC: the next spelling or source) |

**Results.** `Fetched<T>{T value; Trail trail}`. `Trail{warnings, stats}` is a monoid
under `+` (warnings concatenated, stats summed), so a two-stage fetch's trail is stage
1's plus stage 2's. Within a stage the units' warnings come in plan order, then the
merge's. `Stats{exchanges, retries, bytes}` counts sends (retries included), retries and
response bytes. `lost_units(trail)` lists the units of every `UnitFailed` and
`ChainStopped`: a fetch with any is not the provider's whole answer, so it is not cached
(§6.5) and a catalog build with any replaces nothing (§6.7).

### 5.2 Stages and units

A plan is not a list: what to fetch next depends on what came back. Two compositions
cover the two kinds of dependency.

- **Within a stage, a chain per unit.** A stage starts with a list of units; each
  settled unit names its successors (`next`): the next page, or the next NDBC spelling
  or source. Most units have none.
- **Between stages, a bind.** Stage 1's value is a different type that stage 2's plan
  needs whole, so it becomes stage 2's request (`Then`, §5.5). USGS resolves the
  series, then fetches it; a CO-OPS catalog reads the station lists, then each
  station's datums.

**`FetchSpec`** (`steps.hpp`) is one stage: the types `Request`, `Unit`, `Target`,
`Parsed`, `Part` and `Value`, and static functions over values.

| Function | Contract |
|---|---|
| `initial(request, now) -> expected<vector<Unit>, Error>` | the units in plan order; an error fails the fetch before any exchange |
| `targets(request, unit) -> vector<Target>` | the unit's exchanges, at least one (two for a CO-OPS pair); none fails the unit `UnitWithoutExchanges` |
| `origin(target) -> Origin` | where the exchange goes; equal to the origin of `wire(target)`'s URL (tested per spec) |
| `label(request, unit) -> UnitLabel` | the unit's name in failures and warnings |
| `next(request, unit, outcome) -> expected<vector<Unit>, Error>` | the successors, in plan order; an error ends the chain (strict: the fetch fails; lenient: `ChainStopped`) |
| `into_part(Received<Parsed>) -> Part` | what a received unit gives the merge |
| `has_data(part) -> bool` | false makes the unit a gap |
| `merge(request, vector<Part>, StopToken) -> expected<io::Read<Value>, Error>` | the parts folded in plan order and finished into the value; the job runs it on the pool |

**`WireSpec`** (`spec/wire.hpp`) adds what a job needs to run the stage:
`wire(target) -> WireRequest{io::wire::Target, optional<EntityTag> if_none_match}` and
`parse(target, Body, io::ReadContext) -> ParseResult<Parsed>`
(`expected<io::Read<SlotResult<Parsed>>, Error>`). Both take the target alone, because
stage 2's request lives inside `Then`, out of the job's reach: a target carries what
its parse needs (USGS: the epoch; NDBC: the extent to clip to). Units carry their
requests already spelled (`SpelledWindow`, `Spelled<PlanUnit>`, `FileTarget`), checked
when the unit is planned, so `targets` cannot fail; a window or file that cannot be
named fails there with `UnsupportedRange`. `Body{text, content_type, etag, status}` is
the answer as the parse sees it; a parse reads a body that is not 2xx only for the
refusal it states (§5.3). `OneStage<S>` and `TwoStages<S1, Bind, S2>`
(`spec/plan.hpp`) name a fetch's machine, events and steps for the job.

**Slots.** Each target of a unit is a slot. `SlotResult<P> = variant<P, Absent>`:
`Absent` is a success value of a parse (CO-OPS's "No data was found") or of the
machine (NDBC's 404), never an error. `UnitOutcome<P> = variant<Received<P>, Absent>`:
a unit is `Absent` only when every slot is. `Received<P>` is made only by
`Received::make`, which refuses an all-`Absent` list, so `first()` always names a
parsed slot. A CO-OPS pair with one absent half keeps the other and warns
`PartlyAbsent`.

**Plan order.** Each unit has a path: initial unit *i* is `{i}`, and the *k*-th
successor of path *p* is `p + {k}`. Plan order is the paths' lexicographic order, so a
unit's successors come right after it: NDBC's fallbacks keep the precedence order and
a window's pages stay in sequence. Parts are merged, and warnings reported, in this
order, whatever order the exchanges completed in.

**The stages** (namespaces under `mov::fetch`):

| Spec | Request → value | Initial units | `next` |
|---|---|---|---|
| `coops::DataSpec` | `core::coops::Request` → `coops::Result` (§6.1) | the windows of `split(aligned(range, 1 min), max_window(product))`, in time order; one exchange each, two for observed versus predicted | none |
| `usgs::SeriesSpec<R>` | `Continuous` or `Daily` → the site's series rows (stage 1); `StationId<Usgs>` → `SeriesSet` (the picker, §6.6) | one `Resolution` page of `combined-metadata` | the next page, at most `max_resolution_pages` (4) |
| `usgs::ContinuousSpec` | `DataRequest<Continuous>` → `TimeSeries` | one per (epoch, window): the resolved epochs in precedence order (the epoch begun last first, decision 37), each epoch's windows of `split(aligned(range, 1 s), 1000 d)` in time order | the window's next page, under the paging rules below |
| `usgs::DailySpec` | `DataRequest<Daily>` → `DailySeries` | one per epoch, in precedence order (daily values have no window limit) | the next page; pages come in no time order, so the guard checks no positions |
| `ndbc::StdMetSpec` | `core::ndbc::StdMet` → `io::Part` | one file per source in precedence order, from the range and `now` (`ndbc::initial`): `h{y}` for each year of the range before the current one, from 1970; each past month of the current year in the range; `realtime2` when the range began before `now` and ends after `now` − 45 days | after an absent file (`ndbc::fallback`): last year's `h{y}` → that year's months; a month's letter spelling → its decimal one (October to December) → the latest-month file |
| `catalog::CoopsListsSpec`, then `CoopsDatumsSpec` | `CoopsRequest` → `ListedStations`; `DatumsRequest` → `io::CoopsCatalog` | the four station lists; then one `datums.json` per asked station (every one in a full sweep; a refresh's carry-forward, decision 89) | none |
| `catalog::UsgsCatalogSpec` | `UsgsRequest` → `io::UsgsCatalog` | the first page of the catalog query (D33) | the next page, at most `max_usgs_catalog_pages` (16) |
| `catalog::NdbcCatalogSpec` | `NdbcRequest` → `io::NdbcCatalog` | `activestations.xml` | none |
| `github::ReleaseSpec` | `ReleaseRequest{optional<EntityTag>}` → `Release` | the latest release | none |

The two binds are `usgs::Resolve` (`usgs::bind`: `core::usgs::resolve` over the rows;
`DataRequest<C>` is made only by it) and `catalog::CoopsBind`. Because the merge folds
in plan order with a left bias (§5.4), the later-begun USGS epoch wins where epochs
overlap, and NDBC's quality-controlled file wins over a later source.

**Paging rules** (`paging.hpp`, N B1). A server that hands out `next` links must not
keep the client paging forever, in a cycle, or backwards. `PageGuard<Link, Position>`
is the state of one chain, a value carried in the unit; `after(PageSummary)` gives the
next page's guard and link, the end of the chain, or a `PagingError`:

| `PagingRule` | Broken when |
|---|---|
| `no_progress` | the page's first position is not after the last position seen |
| `empty_page_with_link` | a page without rows has a next link |
| `link_repeated` | the link was already followed in this chain |
| `page_limit` | the chain would pass `max_pages({span, cadence, page_rows}) = ceil(span / cadence / page_rows) + 2` |
| `outside_window` | a continuous page holds rows outside the window it was asked for (checked in `usgs::next`, the first page included) |

USGS asks for 50,000 rows a page (`page_rows`) and budgets a window at one value a
minute. Its links are io's `Verbatim` (§4.1). `usgs::link_to_follow` applies the echo
rule of §4.3: a `cursor` link is always followed, an `OffsetEcho` only from a chain's
first page; from a later page it would re-read the window, so it ends the chain.

### 5.3 Policies

**What an outcome means** (`policy.hpp`). The three `classify` overloads are constexpr
and total:

| Input | `Verdict` |
|---|---|
| HTTP 2xx | `accept`: the body is parsed |
| HTTP 400 where the origin's row says `read_body` (CO-OPS) | `refusal` (decision 40): the body is parsed for the refusal it states |
| HTTP 429 | `cool_down`: the origin waits, then the exchange is retried |
| HTTP 500, 502, 503, 504 | `retry` |
| HTTP 404 where the row says `absent` (NDBC) | `absent`: the file does not exist |
| HTTP 404 where the row says `read_body` (none yet) | `absent_or_refusal`: the body is parsed. A parse that gives `Absent` makes the exchange absent; a refusal decides as at a 400; for anything else, data included, the unit fails `HttpError` with the 404 |
| any other status (a 3xx too: redirects are the transport's) | `fail`, without its body being read |
| `TransportErrc` `inactivity_timeout`, `too_slow`, `connection_refused`, `connection_closed` | `retry` |
| `TransportErrc` `host_not_found`, `tls`, `redirect_refused`, `body_too_large`, `other` | `fail` |
| `ServiceErrc` `gateway` | `retry`, as a 5xx |
| `ServiceErrc` `station_or_system` | `retry`, once per exchange slot (the machine counts) |
| `ServiceErrc` `rate_limited` | `cool_down`, as a 429 |
| every other `ServiceErrc`, `api_key_invalid` included | `fail`: never a silent retry without the key |

- **A CO-OPS 400.** The spec reads the body through `coops::refusal_of`. The machine
  then enforces the rule whatever the spec returns: a service refusal
  (`io::wire::is_service_refusal`) decides as it would in a 200; `TaskFailed`,
  `OutOfMemory` and `Cancelled` stay as they are (our failures, not the server's);
  anything else (data, no data, a parse error, the gateway's message) fails the unit
  `HttpError{400}`.
- **`reads_body(verdict)`** is true for `accept` and `refusal`. The transport counts
  every body against the cap, and reports a refused compressed body as
  `body_too_large` only for a status whose body the machine reads (§6.2).

**Retries** (`retry.hpp`). `RetryPolicy` is built by `make(Fields)`, which checks the
bounds, or by a named policy:

| Field | Default | Bounds |
|---|---|---|
| `max_attempts` (sends of one slot, the first included) | 4 | 1 to 16 |
| `base`, `cap` (backoff) | 1 s, 30 s | 1 ms ≤ `base` ≤ `cap` ≤ 1 h |
| `max_retry_after` | 120 s | 1 s to 1 day |

`defaults()` is the table's defaults; `single_attempt()` sends once (the update
check). Attempts count per exchange slot, so the two exchanges of a paired unit retry
independently, and `station_or_system`'s extra attempt counts against `max_attempts`.

- `backoff(policy, attempt, server_wait, Jitter)`: the server's wait as it is,
  otherwise full jitter, uniform in `[0, min(cap, base · 2^(attempt − 1)))`. `Jitter`
  is a number in [0, 1) that the caller passes with every event, so the machine holds
  no generator and a test decides every delay.
- `retry_after(value, date)`: delta-seconds, or an HTTP-date (all three forms of RFC
  9110 §5.6.7) taken relative to the response's own `Date`, never the local clock. At
  least 1 s; not clamped above. A wait longer than `max_retry_after` fails the unit
  `RateLimited` instead, so a long wait is reported, not hidden.

**Cool-downs.** Every 429, retried or not, emits a `CoolDown` step for the server's
wait (or a backoff), at least `min_cool_down` (1 s), so other jobs do not hammer an
origin one job saw refuse. An accepted response with `X-RateLimit-Remaining` ≤ 0 cools
the origin for its `Retry-After`, else the policy's `base`, and is kept: the data is
good. The machine also holds its own sends to a cooling origin; a hold longer than
`max_retry_after` fails the unit `RateLimited`. Another fetch may be the one that heard the host ask
for so long a pause. Then an exchange queued at the gate for that host fails too, whether it was
queued before the pause began or during it: the job answers it with `Withheld{pause}`, an `Outcome`
beside the response and the transport's error, and the machine fails its unit.

What a pause does to the fetches that need the host (`PauseFrom` says who asked for it):

| A fetch that | Asked by the server, longer than `max_retry_after` | Asked by the server, shorter | Our own backoff |
|---|---|---|---|
| was refused | ends `RateLimited` | waits, then retries; the stall clock stands still | waits, then retries; the clock runs |
| sends its next request, knowing of the pause | ends `RateLimited` (`Machine::send`) | waits; the clock stands still | waits; the clock runs |
| is queued, or starts, during the pause | ends `RateLimited` (`Withheld`) | waits; the clock stands still | waits; the clock runs |
| waits out a shorter pause of its own | the same, once its own is over | waits for the longer one | waits for the longer one |
| has a request in flight | that request goes on | goes on | goes on |

- A refused fetch also ends when its attempts are used up.
- `Machine::send` applies the limit no matter who asked for the pause. So a fetch whose own backoff
  is longer than `max_retry_after` ends there too.
- **No pause holds a host for more than an hour** (`longest_host_pause`, in the gate; PROVISIONAL).
  A Retry-After can be a Unix time by mistake, some 56 years, and the host would then stay closed
  until the app is started again. The fetch that was refused still reports the server's number.
  After the hour one request goes out, and a server that still means it says so again.

**Host limits.** Admission is per server: `host_of(Origin) -> Host` goes by the server's name in
the origins' rows (§4.1), which also hold the limits, and
`policy(Host, KeyPresence) -> HostPolicy{max_in_flight, min_spacing}`, across every job
and every origin of the host. The two CO-OPS origins are one host
(api.tidesandcurrents.noaa.gov): they share its places and spacing, a 429 from either
pauses both, and an interactive `coops_data` ticket goes ahead of a background
`coops_metadata` one. Origins stay distinct for classification and the wire.

| Host | Origins | `max_in_flight` | `min_spacing` |
|---|---|---|---|
| `api.tidesandcurrents.noaa.gov` | `coops_data`, `coops_metadata` | 2 | 200 ms |
| `api.waterdata.usgs.gov` | `usgs` | 2 without a key, 4 with one | 0 |
| `www.ndbc.noaa.gov` | `ndbc` | 1 | 250 ms |
| `api.github.com` | `github` | 1 | 0 |

**`OriginGate`** (`gate.hpp`) applies them, per host: a second pure state machine, which the
`Network` drives (§6.3). Every call takes `now` and returns the exchanges to start
(`Admit{job, exchange}`).

| Call | Effect |
|---|---|
| `enqueue(Ticket{job, exchange, origin, priority}, now)` | queues an exchange |
| `release(job, exchange, now)` | the exchange is over, or a queued one is withdrawn |
| `abort_job(job, now)` | withdraws every ticket of the job, queued or in flight |
| `cool_down(origin, pause, from, now)` | holds the tickets of the origin's host; the longest cool-down wins. `from` says whose pause it is: `server` for a Retry-After, `us` for our own backoff |
| `held_for(host)` | what is left of a pause its server asked for; 0 without one |
| `set_key(KeyPresence, now)` | the new limits apply at once; queues, tickets in flight and cool-downs stay |
| `tick(now)`, `next_wake()` | admits what spacing or a cool-down held back; when the driver must tick next |

Within a host the most urgent class goes first (`fetch::Priority`): `interactive`, the
selected station and the CLI; `secondary`, the compared stations (chart-design §6.3);
`background`, the catalog refreshes and the update check. None starves: a class that has waited
while 4 tickets of other classes went is next (`turn_after`); of several such classes, the one
passed over longest goes first. The count ends with the class's last ticket, because a ticket that
comes later has not waited. Within a class the jobs take turns, each job's tickets in the order
queued. After any call nothing the rules allow is left waiting.

**Exchange limits** (`limits.hpp`). There is no fixed per-exchange deadline: a large
page on a slow link is legitimate.

| `ExchangeLimits` | Default | Failure |
|---|---|---|
| `inactivity` | 30 s without a byte | `inactivity_timeout` |
| `min_bytes_per_window`, `throughput_window` | 64 KiB in every 60 s window after the first byte | `too_slow` |
| `max_body_bytes` | 64 MiB, decompressed | `body_too_large` |

`ThroughputCheck` judges the floor and the cap from the progress the transport
reports. Windows are consecutive from the first byte, so a drip that keeps the
inactivity timer quiet still fails at the end of the first window it cannot fill. The
clocks start when the transport starts the exchange, not when it was queued.

**Fetch deadline.** `Options::deadline` is an absolute time. Past it the machine aborts
everything and finishes `DeadlineExceeded`. It arms its own timer for it, since a hung
exchange sends no event. The app sets none: the user cancels, and a fetch stops after
120 s without a sign of life (`app::StallClock`, gui-design §4.3); a refresh of a station list
also after 15 minutes without one more of its requests done (`refresh_progress_timeout`). The CLI's
`--timeout` sets it, per station (§9.2).

### 5.4 Parts and merging

Parts and their merge are io's (`mov/io/part.hpp`), where the parsers build them;
`fetch/part.hpp` re-exports the names.

- **`io::Part`** is one unit's data by column: each column a `core::TimeSeries` keyed
  by its own quantity (`ColumnKey`), so a key cannot disagree with its series. A
  predicted water level is its own quantity, so a CO-OPS pair is two columns.
- **`combine(a, b) -> expected<Combined{Part, DropTally}, MergeError>`** is the union
  column by column. Where both have a column, the quantity, label and datum must agree
  (`MetaMismatch`, the metas-agree law); then `b`'s values are converted exactly to
  `a`'s unit (`UnitMismatch` when they cannot be: NDBC's `VIS` is in `mi` and `nmi`
  across eras, which convert); the rows are the union by time, `a`'s row winning on
  equal times.
- **Left bias is the precedence rule.** The earlier part in plan order wins, so no
  provider needs overlap code of its own. Dropped rows are counted: `fold` emits one
  `duplicate_times_dropped` per column that dropped rows. CO-OPS windows are disjoint,
  so theirs is zero (tested, N S8).
- **`fold(parts)`** is `combine` from the left, starting from the empty part, with each
  column built once (457 parts of 5,760 rows: 65 ms; Clang 20, release). `combine` is
  exactly associative when a column has one unit; with conversions, the plan-order
  fold (always to the first part's unit) defines the result.
- **`fold_daily`** is the same union by day for `DailySeries`, which also checks the
  statistic. **`clip(part, range)`** keeps the rows in a range: NDBC's latest-month
  file has no year in its name, so its rows are clipped to the source's extent before
  the merge.

Each spec's `merge` folds its parts and builds the stage's value. The machine moves
the request and the parts out in the `Merge` step; the job runs it on the pool with a
`StopToken` and feeds the result back as `event::Merged` (§6.3). No sentinel unit
stands for the merge.

### 5.5 The machine

`Machine<S>` (`machine.hpp`) is one stage as a state machine over events. The job
performs the steps it returns and feeds back what happened.

```cpp
template <FetchSpec S>
class Machine {
 public:
  [[nodiscard]] static Started<S> start(typename S::Request, Options, core::Time now);
  [[nodiscard]] Steps on(Event<S>, core::Time now, Jitter);  // one event, its steps
  [[nodiscard]] Steps tick(core::Time now);                  // the clock alone
  [[nodiscard]] bool finished() const noexcept;
  [[nodiscard]] IdCursor next_ids() const noexcept;          // for a following stage
};
```

`Started<S>{machine, steps}` holds the machine and its first steps.
`Options{strictness, retry, deadline, priority, ids, max_units, cooling}`:
`max_units` (10,000) caps the plan (`UnitLimit`); `ids` and `cooling` are what a
second stage inherits from the first.

| Event | Sent when |
|---|---|
| `Completed{ExchangeId, Outcome}` | an exchange is over; `Outcome = variant<Response, TransportErrc, Withheld>`: `Response{status, retry_after, rate_remaining, bytes}` (the body stays with the job), the transport's error, or `Withheld{pause}`, never sent (§5.3) |
| `WaitElapsed{TimerId}` | a timer the machine asked for fired |
| `Parsed<P>{ExchangeId, expected<io::Read<SlotResult<P>>, Error>}` | a `Parse` step's task ended |
| `Merged<V>{expected<io::Read<V>, Error>}` | the `Merge` step's task ended |
| `Cancel` | the caller cancelled the fetch |

| Step | The job |
|---|---|
| `Send<Target>{id, target, origin, priority}` | queues the exchange at the origin's gate |
| `Wait{TimerId, delay}` | starts a timer (a retry delay, a cool-down hold, the deadline) |
| `CoolDown{origin, for_}` | tells the gate |
| `Parse<Target>{id, target}` | parses the body of exchange `id` on the pool |
| `Merge<Request, Part>{request, in_plan_order}` | runs `S::merge` on the pool |
| `Abort{exchanges, parses}` | aborts the exchanges and stops the parses |
| `Units{done, total}` | reports it; `total` grows when a unit adds successors |
| `Finish<V>{expected<Fetched<V>, Failure>}` | delivers the result; nothing follows |

- **Ids.** Every send gets a fresh `ExchangeId`, so a late completion of an aborted
  attempt is never taken for its retry. `TimerId`s come from the same counter.
  `IdCursor` is opaque: `IdCursor::job_start()` for a job's first stage,
  `Machine::next_ids()` for the next, so no id is reused within a job.
- **Clock.** Every event carries `now`. The feed must be monotonic; an earlier `now`
  than one already seen is taken as the latest seen. A timer that fires early (Qt's
  coarse timers) waits again for the rest. A start `now` or deadline beyond ±10,000
  years fails `ClockOutOfRange`, and delays saturate, so the arithmetic cannot
  overflow.

**Laws** (property tests over generated scripts, and `fuzz_fetch_machine`; §10.1):

- Total: an event naming an unknown, aborted or finished id, a `Merged` before the
  `Merge` step, and any event after `Finish` return no steps (unless the deadline has
  passed, which finishes the fetch).
- Each `Send`'s id appears later in exactly one accepted `Completed` or in an `Abort`;
  a slot is sent at most `max_attempts` times.
- No `Send` goes to an origin before its cool-down ends; every 429 and every exhausted
  rate limit emits a `CoolDown`.
- Exactly one `Finish`, and nothing after it. After `Cancel` or past the deadline only
  an `Abort` comes before it.
- A successful `Finish` holds the merge of exactly the parts of the units that neither
  failed nor were absent, in plan order.
- `Units.done` is monotone and reaches `total` on success.

**`Then<S1, Bind, S2>`** (`then.hpp`) is stage 1, then stage 2, as one machine with the
same `start`/`on` protocol; its `Event` and `Step` variants hold both stages'
alternatives, which must be distinct types so each names its stage. It owns what
crosses the boundary:

- Stage 1's `Finish` never reaches the job. A failure becomes the fetch's; a value goes
  through `Bind::bind(request, value) -> expected<S2::Request, Failure>`, and stage 2
  starts in the same call.
- A `Cancel` latches: once seen, stage 2 never starts.
- Stage 2 continues stage 1's ids, clock and cool-downs, and keeps its absolute
  deadline, strictness, retry policy, priority and unit cap.
- Progress is offset by stage 1's total, and the result's trail is stage 1's plus
  stage 2's.

### 5.6 Partial results

`Options::strictness` is `strict` by default. `lenient` is the CLI's `--partial` and
every catalog build (`catalog_options()`, §6.7).

| Unit outcome | Strict | Lenient |
|---|---|---|
| data | kept | kept |
| no data (CO-OPS "No data was found", an empty USGS page with no link, an NDBC file absent after its fallbacks) | gap | gap |
| failure after its retries (transport, HTTP, service, parse) | `Finish{Failure{error, unit}}`; the rest is aborted | gap and `UnitFailed{unit, error}`; the unit's io warnings and `Retried` are kept |
| a paging rule broken | the same failure | the page's data is kept, with `ChainStopped` |
| cancelled, or past the deadline | `Finish{Failure{Cancelled}}` or `{DeadlineExceeded}` | the same |

- **`NoData`** is decided only when every unit is done, and only when no unit had data
  and none failed.
- **A lenient fetch with failed units and no data** is a `Failure`: the error of the
  first failed unit in plan order. `NoData` would hide the failures.
- **Which failure a strict fetch reports** is the first to arrive. When two units fail
  concurrently that depends on completion order, so tests assert only that the
  reported unit is one of the failed ones. v4 overwrote earlier errors with later ones
  and ignored failing chunks (L2, L3).

---

## 6. providers: the Qt edge

`src/providers/` (`mov_providers`, namespace `mov::providers`) is built only with
`MOV_ENABLE_QT`. `QFuture` and `QString` are in its interface, and Qt Concurrent (the
templates of `guarded.hpp` and `detail/job.hpp` start pool tasks); Qt Network stays
private. It runs fetch's machines (§5) against HTTP and adds nothing to
their rules. Where the build differs from revision 2, and why: Appendix B, §6.11.

| Header (`src/providers/include/mov/providers/`) | Holds |
|---|---|
| `network.hpp` | `Network`, `NetworkOptions`, `FetchOptions`, `Result<V>` (§6.1) |
| `data_providers.hpp` | `CoopsProvider`, `UsgsProvider`, `NdbcProvider`, their values, `Fetcher`; the consumer rules of §6.4 |
| `take_finished.hpp` | `take_finished`: how a continuation moves its result out (§6.4) |
| `catalog.hpp` | `CatalogBuilder`, `CatalogStore`, `Loaded`, `CatalogRefresh`, `RefreshStop`, `Refreshed`, `Accepted`, `RefreshProblem` (§6.7) |
| `forward_clock.hpp` | `ForwardClock`, `ClockSources` (§6.1, Clock) |
| `chain.hpp` | `Head`, `keep`, `KeptChain`: how an owner keeps and stops a fetch (§6.4) |
| `progress.hpp` | `ProgressView`, `ProgressWatch`: a fetch's progress, read-only (§6.4) |
| `serial_queue.hpp`, `guarded.hpp` | `SerialQueue`, `Posted`, `TaskStop` (one task at a time on a thread of its own; `docs/gui-design.md` §3.4); `run_guarded`: a task's throw becomes a value (over `fetch::guarded` and `Thrown`, `mov/fetch/thrown.hpp`) |
| `update_check.hpp` | `UpdateCheck`, `classify_update`, `UpdateOutcome` (§6.8) |
| `transport.hpp`, `qnam_transport.hpp` | the `Transport` seam, `HttpRequest`, `Completion`, `Exchange`; the real transport (§6.2) |
| `api_key.hpp`, `url.hpp`, `user_agent.hpp` | `ApiKey` (§8), `to_qurl`, `default_user_agent` |
| `describe.hpp` | fetch's `describe` and `printable`, plus `describe(ApiKey)` (§6.9) |
| `detail/job.hpp`, `detail/result_cache.hpp`, `detail/same_origin.hpp` | the implementation, in `detail/` so the tests can reach it (§6.3, §6.5, §6.2) |

### 6.1 Objects

```cpp
namespace mov::providers {
template <class V> using Result = std::expected<fetch::Fetched<V>, fetch::Failure>;

struct FetchOptions {
  fetch::Priority priority = fetch::Priority::interactive;
  fetch::Strictness strictness = fetch::Strictness::strict;
  std::optional<std::chrono::milliseconds> timeout;  // from the fetch's start
  std::optional<fetch::RetryPolicy> retry;           // the Network's when absent
  CacheUse cache = CacheUse::read;                   // or renew (§6.5)
  std::optional<core::Latest> latest;                // the span, if the range is the latest one (§6.5)
};

struct NetworkOptions {
  fetch::RetryPolicy retry = fetch::RetryPolicy::defaults();
  QString user_agent = default_user_agent();
  std::size_t cache_bytes = std::size_t{256} << 20;  // either bound 0: no cache
  std::size_t cache_entries = 64;
  std::optional<core::Time> clock_start;             // replays and tests
  ClockSources clock_sources;                        // tests: what the clock reads
  std::optional<std::chrono::milliseconds> update_interval;  // tests: in place of the origins' (§6.5)
};

class Network final : public QObject {
 public:
  Network(NetworkOptions, std::unique_ptr<Transport>, QObject* parent = nullptr);
  void set_usgs_key(std::optional<ApiKey>);
  [[nodiscard]] static std::size_t live_jobs() noexcept;  // the tests' leak check
};
}
```

**`Network`** is the fetches' hub. It lives on the thread that runs the event loop:
the app has one for the process, on the GUI thread; the CLI's `NetworkRunner` makes one
per command, on the main thread (§9.2). It owns, in destruction order: the jobs
(shut down first), the result cache, the origin gate, the API key, the transport
(last).

- **Clock.** `now()` is a `ForwardClock` (`forward_clock.hpp`), which the app's clock is too:
  `clock_start`, or the system clock at construction, plus the steady clock's elapsed time. Linux's
  steady clock (`CLOCK_MONOTONIC`) stands still while the computer sleeps; those of macOS and
  Windows go on. So when the wall clock has gone more than 5 s further than the steady one, the
  readings go forward by the difference. They never go back. The gate and the machines see only
  this clock, so a wall clock that is set back stretches no cool-down.
  One that is set ahead looks like a sleep: the readings follow it, a cool-down and a timeout end
  early, and when it is set back they stay ahead until it has caught up with them or the program is
  started again.
  `FetchOptions::timeout` becomes the machine's deadline (`now() + timeout`) when the
  fetch starts. A fixed `clock_start` makes NDBC's plans, which depend on `now`,
  replayable.
- **Key.** `set_usgs_key` stores the key and calls `OriginGate::set_key`. The key is
  attached to a request when the row of the URL's origin (`io::wire::origin_of`) has
  `Credential::usgs_key` (`takes_usgs_key`), which a static_assert allows for the USGS API's host
  only; a `Q_ASSERT` checks that the spec's origin agrees.
- **User agent.** `MetOceanViewer/<version> (+https://github.com/zcobell/MetOceanViewer)`,
  on every request.

**The providers** hold a `Network*` and nothing else. Each `fetch` returns the head of its
own result, `Head<Result<Value>>` (`chain.hpp`, §6.4): a `QFuture<Result<Value>>` that
finishes on the `Network`'s thread, which only `keep()` opens:

| Provider | `fetch` takes | `Value` | Plan |
|---|---|---|---|
| `CoopsProvider` | `core::coops::Request`, `FetchOptions` | `CoopsValue` = `AtStation<StationId<Coops>, fetch::coops::Result>` | `OneStage<coops::DataSpec>` |
| `UsgsProvider` | `core::usgs::Request`, `FetchOptions` | `UsgsValue` = `AtStation<StationId<Usgs>, variant<TimeSeries, DailySeries>>` | `TwoStages<usgs::SeriesSpec<C>, usgs::Resolve, DataSpecOf<C>::type>` |
| `UsgsProvider::series` | `StationId<Usgs>`, `FetchOptions` | `core::usgs::SeriesSet` (§6.6) | `OneStage<usgs::SeriesSpec<StationId<Usgs>>>` |
| `NdbcProvider` | `core::ndbc::StdMet`, `FetchOptions` | `NdbcValue` = `AtStation<StationId<Ndbc>, io::Part>` | `OneStage<ndbc::StdMetSpec>` |
| `CatalogBuilder::fetch<P>` | `FetchOptions` (default `catalog_options()`) | `io::Catalog<P>` (§6.7) | per provider |
| `UpdateCheck` | `fetch::github::ReleaseRequest` | `fetch::github::Release` (§6.8) | `OneStage<github::ReleaseSpec>` |

- `fetch::coops::Result = variant<TimeSeries, ObsVsPred, PartialPair{present, PairHalf
  missing}, WindSeries{speed, direction, gust}>` mirrors `core::coops::shape()`. A pair
  whose one half had no data in any window is a `PartialPair`: an `ObsVsPred` cannot
  hold a missing half, and a bare `TimeSeries` would hide that it is half of a pair.
- An NDBC value is the columns keyed by quantity, every column the files' headers
  name. The station's name and position are its catalog entry's; the app joins them.
- `fetch::series_of` (`spec/series.hpp`) takes any of the three values apart into
  plain series for whatever shows or writes it.
- `Fetcher<P>` is the concept the three data providers model: `p.fetch(Request)` gives
  `Head<Result<P::Value>>`.

### 6.2 Transport

`Transport` (`transport.hpp`) is the seam the tests replace: one request in, one
completion out, later.

```cpp
struct HttpRequest { QUrl url; fetch::Origin origin; QByteArray user_agent;
                     std::optional<ApiKey> api_key;
                     std::optional<fetch::EntityTag> if_none_match; };
struct Answered { fetch::Response response; QByteArray body; QByteArray content_type;
                  std::optional<fetch::EntityTag> etag; };
using Completion = std::variant<Answered, fetch::TransportErrc>;

class Transport {
 public:
  using Done = std::function<void(Completion)>;
  [[nodiscard]] virtual Exchange start(HttpRequest, QObject* receiver, Done) = 0;
};
```

- **Contract.** `done` is called at most once per exchange, always posted to
  `receiver`'s thread (queued), never from inside `start()` or `abort()`, never after
  the `Exchange` is aborted or destroyed, and not after `receiver` is destroyed.
- **`Exchange`** is a move-only handle the job owns. Destroying it aborts the exchange;
  one that already completed aborts nothing.
- **A transport sees only HTTP.** The `Network` builds the `HttpRequest` (`to_qurl`,
  the user agent, the key). `to_qurl` percent-encodes a composed target
  deterministically, so a recorded exchange matches it, and sends a verbatim link as
  the server wrote it.
- **`EntityTag`** is 1 to 1024 visible ASCII bytes, so a malformed ETag cannot travel
  back into `If-None-Match`.

`QnamTransport` is the real one, over `QNetworkAccessManager`, on the `Network`'s
thread only:

| Concern | Rule |
|---|---|
| Ownership | each `QNetworkReply` is unparented and owned by its exchange alone (B23) |
| Abort | cuts the handlers and deletes the reply at once; a completion already posted is dropped at delivery. Only a finished reply is deleted later (it is inside its own signal) |
| Redirects (N B2) | `UserVerifiedRedirectPolicy`, at most 3; followed only to the request's own scheme, host and port (`detail::same_origin`), else `redirect_refused` before a byte is sent there. So never from https to http, and never to another server. A form is followed only by a 307 or 308, which keep it a POST. Under Qt's default policy raw headers, the key included, follow redirects to any origin (§1.5) |
| Timeouts | `setTransferTimeout(inactivity)`; `fetch::ThroughputCheck` judges the decompressed bytes at every `readyRead` and at the final read (`too_slow`, `body_too_large`) |
| Body cap (N S4) | `setDecompressedSafetyCheckThreshold(max_body_bytes)`. Qt's refusal of a compressed body (`UnknownContentError`, 299, with `Content-Encoding`) is `body_too_large` only for a status whose body the machine reads (`fetch::reads_body`): Qt reports statuses it has no error for, a 429 among them, as 299 too, and those are responses |
| Status and errors | any reply with an HTTP status is a `Response` for the machine to classify; a network-level error (Qt's 1 to 199) wins over a status already received, because the body is cut |
| Headers | `User-Agent`; `X-Api-Key` only when the request carries a key, revealed there and nowhere else; never a URL parameter. `Retry-After` is read against the response's `Date` (`fetch::retry_after`); `X-RateLimit-Remaining`, `Content-Type` and `ETag` are passed on |
| TLS | the system trust store; nothing turns verification off (gate, §2.2) |
| HTTP/2 | left enabled (Qt's default for HTTPS); concurrency is the gate's |

The compression ratios P8 measured against the cap are in §1.1 and §1.2.

### 6.3 One fetch

A provider's `fetch` either answers from the cache (§6.5) or calls
`detail::start_job<Plan, Out>`, which makes a `Job` (a `QObject` the `Network` owns),
starts the plan's machine and returns the job's future. `Plan` is `fetch::OneStage` or
`TwoStages`; `Out` is the provider's value, made from the plan's by a move
(`project`).

```text
fetch(request, options)                                    [the Network's thread]
  Job: QPromise<Result<Out>> promise; promise.start()
       QFutureWatcher on promise.future(): canceled() -> post event::Cancel
       steps = Plan::start(request, options, now).steps; perform them
  an event is posted to the job and handled when the loop next runs (never
  re-entrantly): steps = machine.on(event, now, jitter); perform them
    Send     -> build the HttpRequest; OriginGate::enqueue
                admitted -> Transport::start; the Exchange is kept by id
                completed -> the answer is kept by id; post event::Completed
                the gate place is released after the machine has seen the event, or,
                where the origin's row says limits_in_body, the Parsed of its body
    Wait     -> QTimer::singleShot(delay, job) -> post event::WaitElapsed
    CoolDown -> OriginGate::cool_down
    Parse    -> QtConcurrent::run: S::parse(target, body, {limits, stop})
                .then(job) -> post event::Parsed
    Merge    -> QtConcurrent::run: S::merge(request, parts, stop), and the cache's
                copy of the value when the cache would keep it
                .then(job) -> post event::Merged
    Abort    -> destroy the Exchanges (their destructors abort), withdraw the queued
                tickets, set the named parses' stop flags
    Progress -> the head's ProgressView: recorded, and queued to each watch (§6.4)
    Finish   -> insert the cache's copy (a complete success only); add the result
                unless the promise is cancelled; retire the job; promise.finish()
```

- **The gate.** The `Network` owns one `fetch::OriginGate` for every job, starts what
  it admits, and re-arms a single-shot timer at `next_wake()` after every call. A gate
  place is released only after the machine has seen the completion, so a 429's
  `CoolDown` reaches the gate before the next exchange to that origin is admitted. An
  `Abort` withdraws every named queued ticket before it releases the in-flight ones,
  so a cancelled fetch starts nothing more.
- **Bodies.** An answer is kept until its event is handled. A body the machine did not
  ask to parse (a retry, a 304, an absent file) is dropped then. A `Parse` without its
  body fails the unit `TaskFailed` instead of hanging.
- **Tasks.** Parses and the merge run on the global pool with values moved in and out
  (the body, the target, the parts). A task that throws is a value: `OutOfMemory` for
  `bad_alloc`, `TaskFailed` for anything else (`detail::guarded_fetch`, over
  `fetch::guarded` and `fetch::error_of(Thrown)` in `mov/fetch/thrown.hpp`). Each has a
  `core::StopToken` that is set by its own flag (an `Abort`, the job's end), or when
  the promise is cancelled or finished; a task that outlives its job stops too.
- **Result rule.** The job adds the result before `finish()` unless the promise is
  cancelled (asserted): a finished promise without a result crashes its continuation
  (§1.5).
- **The promise finishes last.** By then the job is retired: it holds nothing, the
  gate has dropped its tickets, and the `Network` deletes it later (`deleteLater`). A
  continuation whose context is on the `Network`'s thread runs inside `finish()` and
  may start the next fetch.
- **Two stages.** The job runs one `Then`, whose steps carry either stage's targets,
  parts and parse requests; `SpecByTarget` and `SpecByMerge` find the spec that
  answers a step by its type. The promise is finished once, by the final `Finish`.

### 6.4 Threads, cancellation, consumers (Br)

**Threads.**

| Thread | Runs |
|---|---|
| the `Network`'s (GUI thread in the app, main thread in the CLI) | every provider `fetch`, the jobs, the machines, the gate, the cache, transport callbacks, timers |
| Qt's internal network thread | HTTP |
| the global pool | parse (gunzip included), merge, the cache's copies, catalog reads and writes |
| a `SerialQueue`'s own thread | its tasks, one at a time (the CLI's writes; the app's netCDF reads and settings writes) |
| the consumer's context thread | delivery, through `then(context, …)` |

What crosses threads is values, moved: the body `QByteArray` (io reads a `string_view`
of it), targets, parts, results. No `QObject` pointer and no job reference crosses.

- **A `fetch` from any thread but the `Network`'s ends the process** (`qFatal`), in
  release builds too. It would race on the jobs, the gate and the cache, so it is a
  programming error that stops at once, not a failed future. `CatalogStore::load`
  checks the same.

**How a consumer holds a fetch** (stated at the declarations in
`data_providers.hpp`):

- **One stage, with a context: `keep(head, context, f)`** (`chain.hpp`). A fetch's
  `Head<T>` is move-only and opens only through `keep()`, which attaches `f` (it takes
  the `QFuture<T>` and returns void) with `then(&context, f)` and returns a move-only
  `KeptChain`. A head is never handed to two consumers; a cache hit gives each consumer
  a head of its own, finished on the `Network`'s thread like a job's.
- **Cancel with `KeptChain::cancel()`.** It calls `cancelChain()` on the kept future,
  which on Qt 6.11.3 reaches the job's promise (§1.5); `cancel()` on a continuation
  does not, and is not used. A test pins both (§10.2), so a Qt update that changes them
  fails CI. A default `KeptChain` holds nothing; destroying or assigning one cancels
  nothing; `cancel()` lets the future go.
- **Never `cancelChain()` a finished chain.** `KeptChain::cancel()` cancels only when
  the chain has not finished. On Qt 6.11.3, `cancelChain()` on a finished chain whose
  head finished before `then()` attached it hangs (below). "Unfinished" is
  `not isFinished()` alone: `isValid()` is false for a continuation that has not
  started, so the CLI's first version, which also required it, never cancelled a
  pending fetch (fixed in GP; Appendix B §6.12).
- **Keep only chains that a cancel can walk safely** (`docs/gui-design.md` §3.4): a
  kept chain is one stage with a context on the `Network`'s thread, attached directly
  to a head that finishes on that thread (a job's promise, a cache hit's promise, the
  refresh's build). The types hold it: only the providers make a `Head` (through
  `detail::HeadAccess`), and `keep()` ends the process (`qFatal`) unless the head, the
  context and the caller share one thread. Work after the head that runs on the pool
  (a refresh's settle, a display derivation, `run_guarded` on the pool) is never part
  of a chain that is cancelled.
- **Take the future, not the value.** Qt hands a continuation that takes the value a
  copy. Every continuation takes the `QFuture<T>` and moves the result out with
  `take_finished(future)`: `takeResult()` on a finished future, `qFatal` on one that
  is not, and the one future read the `no_blocking_calls` gate allows outside the test
  driver. `takeResult()` moves with `std::move_if_noexcept`, so `take_finished` requires
  a `T` with a noexcept move (a `static_assert`); `io::Part` declares one, since MSVC's
  `std::map` move may throw and would make every NDBC result a deep copy. A continuation does not run when the chain was cancelled, so the result is
  there.
- **Destroying the context drops a continuation not yet run.** The CLI's `Session` is
  the context of its own continuations for that reason.

**Progress, read-only** (`progress.hpp`, G5). An owner shows "3 of 5 requests"
(decision 82) without a second way to stop or read the fetch:

- `Head<T>::progress()` returns a `ProgressView`, a copyable value that is taken before
  `keep()` consumes the head. It has `latest()` (the last `fetch::Progress` the job
  reported, `nullopt` before the first) and `watch(context, on_change)`. It has no
  cancel, no future and no result.
- `watch()` returns a move-only `ProgressWatch`. The callback first gets the latest
  progress (a job reports `{0, n}` inside `fetch()`, before anyone can watch), then every
  later change in order. Each call is queued to `context` and never made from inside the
  job, so the callback may cancel the fetch through its `KeptChain`, start another fetch,
  or destroy the watch. Destroying the watch or the context ends the calls, including
  calls already queued. (The four-argument `keep()` below may make its last call
  synchronously.)
- The caller, `context` and the head share one thread, as for `keep()`; anything else
  ends the process (`qFatal`). `latest()` and `~ProgressWatch` check the thread the same
  way. The job, the watch and every call are then on the `Network`'s thread, so the
  job's `detail::ProgressFeed` needs no lock.
- A watch on a view with no feed (a head with no job behind it: a cache hit, finished at
  once) is inactive and reports nothing; `active()` says so.
- **Order.** A plain watch's calls are queued, so a change can arrive after the kept
  stage, the last `{n, n}` included. A job finishes in the turn that reports its last
  change in two cases, and the same-thread stage then runs inside `finish()`, before the
  change's queued call:
  - always when the last unit ends a fetch that fails: a unit settled absent (a 404) or
    failed leniently with no data anywhere gives `NoData` in the same step
    (`maybe_finish`);
  - when the merge finishes on the pool before its continuation is attached. Qt then runs
    the continuation at once, and the job's drain handles the merged event in the same
    turn. This showed up as a flake under load: about one full run in two with the pool
    on two CPUs, never on a cold pool.

  A change queued before `KeptChain::cancel()` also arrives after the cancel.
- `keep(head, context, f, on_progress)` gives the order an owner needs. The chain owns
  the watch. Changes are queued calls, as for `watch()`, except possibly the last. The
  stage drops the watch, which drops a call still queued. If the latest progress was not
  the last change `on_progress` heard, the stage tells it synchronously, then calls `f`.
  When the head had finished already, that is inside `keep()`.
  - So `on_progress` always hears the last change before `f`, and nothing after `f` or
    the cancel. A change between two others can be skipped that way, never the last.
  - The synchronous call has `f`'s rules: it runs inside the head's `finish()` (or
    `keep()`). If it cancels the chain or destroys `context`, `f` is not called (a
    shared `stopped` flag and a `QPointer` on the context).
  - `cancel()` drops the watch too.

  `SelectionFetch` and the CLI's `launch_more` (G15) use it. `SelectionFetch` maps
  progress only while `Loading` for the current generation.
- A job's shutdown (`~Network`) does not close its feed; it only stops publishing, so a
  watch hears no change after it.
- Progress is advisory: a delivery that cannot allocate (`std::bad_alloc` while queueing
  the call) is dropped, not fatal (`ProgressFeed::publish` is `noexcept`).
- **Units, activity and signs** (`mov/fetch/progress.hpp`). The machine's
  step says the units, `Units{done, total}`. The job adds what a stall clock and a person reading
  the progress need, and publishes `Progress{units, activity, signs}` after each change.
  - `Activity` is what the fetch waits for now: the most hopeful of its exchanges, tasks and pauses
    (`combine`, a maximum with `none` as its identity). `held` is a pause the server asked for
    (Retry-After), of this fetch or of its host. `waiting` is for a place at the origin gate, or for
    the spacing there. `active` is an answer awaited, read, parsed or merged, or a backoff of our
    own. The activity goes back and forth: even a fetch alone at its host is `waiting` for 200 ms
    before each request.
  - `signs` counts signs of life and only grows. A fetch's own signs are a unit done, an answer
    whatever its status, and the bytes of a body (reported once a second at most), so a 21 MB USGS
    page on a slow link is alive. While one of its exchanges waits at the gate, that host's answers
    to any other fetch count too, and so does each full 64 KiB of a body: the `Network` tells its
    jobs (`JobBase::host_heard`). A body's first bytes do not count for those who wait: with a host
    whose answers begin and never end, they would wait 20 minutes. A timeout is no sign, and neither
    is being let through.
  - A Retry-After longer than the policy waits (`RetryPolicy::max_retry_after`, 120 s) fails the
    exchange at once, `RateLimited`. Every exchange queued for that host fails with it, and so does
    one that is queued during the pause (§5.3). So nobody is `held` for an hour, or told that the
    host fell silent. (A fetch in a shorter pause of its own ends when that is over, 120 s later at
    most.)
  - The price of the 64 KiB: a waiting fetch can be told that the host is silent while a body still
    arrives for another one, if 64 KiB of it take longer than the stall clock. The transport's floor
    lets that happen only after a fast start, so it is very unlikely.
- `CatalogRefresh::progress` is the view of the refresh's build head, taken before the
  settle (§6.7); the settle reports no progress of its own.

The job no longer sets the promise's progress (`QFutureInterface::setProgressValue`).
Qt drops a value that follows the previous one within 40 ms (its limit of 25 reports per
second), so the last `3 of 5` before a pause could be lost. A `QFutureWatcher` on a copy
of the head would also give its holder `cancel()`. `test_progress.cpp` pins every
property above, including the owners' use, `keep(std::move(head), *this, g,
on_progress)`, as `launch_more` (G15) and `SelectionFetch` do. It also pins both
finish-in-the-same-turn cases (a scripted head, and a fetch answered 404 everywhere), with
and without the progress overload, and a cancel or a destroyed context inside the
synchronous last call.

**Destruction.** `~Network` moves its jobs out and shuts each down (its exchanges
aborted, its tasks stopped, its promise cancelled and finished) before the transport
goes.

**The Qt 6.11.3 `cancelChain()` hang: root cause (GP).** Read in qtbase `v6.11.3`,
`src/corelib/thread/qfutureinterface.cpp`:

1. `then()` links the continuation's private data to its head's: `setContinuation()`
   sets `continuation->nonConcludedParent = head` (:920). The head clears the link when
   it runs the continuation later (`runContinuation()`, :1043-1045).
2. When the head has already finished, `setContinuation()` runs the continuation at once
   (:931-936) and leaves the link. With a context on the calling thread the continuation
   finishes inside `then()`.
3. A continuation holds its head's future only until it has run. Once the caller's copy of
   the head's future is gone, and for a `QtConcurrent::run` task its runnable, the
   head's private data is deleted and the link dangles.
4. `cancelChain()` on the continuation walks `nonConcludedParent` (:192-205) and calls
   `cancelImpl()` on the freed head, which locks its `m_mutex` (:119). `m_mutex` and
   `continuationMutex` are the first two words of `QFutureInterfaceBasePrivate`
   (`qfutureinterface_p.h:117-118`), where the allocator writes its free-list data when
   the block is freed (glibc's tcache: a pointer and a key), so the mutex reads as
   locked and the thread waits on its futex for ever. In a debugger the main thread sits
   in a mutex lock inside `cancelChain()` that no thread holds: the "self-held mutex" of
   the CLI's old comment.

The CLI met it through its catalog load, `store.load<P>().then(session, …)`, a pool
task that sometimes finished before `then()` attached; the session cancelled that chain
after it had finished. It no longer holds a load at all.

| Reproduction (Qt 6.11.3, GCC 14, Linux x86-64; only the last row is in the repository) | Result |
|---|---|
| A `QtConcurrent::run` head finished and its runnable gone before `then(&context, …)`, the head's future dropped, then `cancelChain()` on the finished continuation (`-O2`; and with ASan) | hangs every run (20 s timeout). ASan reports nothing: Qt is not instrumented, and the freed head is read inside QtCore |
| The same with the head's future kept | returns, but marks the finished head cancelled |
| `then()` attached while the head runs | returns |
| The CLI's old pattern raced: `run`, `then(&context, …)` at once, loop until finished, `cancelChain()`; 2,000 chains a process, 20 processes | 4 processes hung |
| The same as a Catch2 case: 1,000 chains, the loop driven until all finished and the pool idle, then `cancelChain()` on each; `ctest --repeat until-fail:200` | failed on the first repetition in both runs: once hung until the 60 s timeout, once aborted after 30 s with glibc's `malloc(): unsorted double linked list corrupted` (the lock had written into the freed block; the pool's idle threads expire after 30 s, and freeing their memory found the damage) |
| Those chains through `cancel_unfinished` (now `KeptChain::cancel`) | 200 of 200 passed (0.05-0.15 s each) |
| `mov_providers_stress` (§10.2), `--repeat until-fail:200` | 200 of 200 passed (2.9-3.0 s each) |

**Upstream.** This is QTBUG-151272 (also QTBUG-148551), fixed by "QFuture: don't keep a
link to a finished parent in setContinuation()" (qtbase `4a293f8c09`, dev, 2026-10-07,
`Pick-to: 6.12`), which clears the link before running the continuation. It is not on
the 6.11 branch (checked 2026-12-15). A sibling fix, `fa1558fa26` ("keep private class
alive while running a continuation", `Pick-to: 6.12`), closes a use-after-free inside
`runContinuation()` when a continuation drops the last reference to its head.

**Rule 2 of `docs/gui-design.md` §3.4 is sufficient** for the chains the app and the CLI
keep, on 6.11.3 as on 6.12:

- The stale link exists only on a continuation attached to a head that had already
  finished. With a context on the calling thread that continuation has finished when
  `then()` returns, so `KeptChain::cancel` never cancels it (`test_chain.cpp` pins that
  Qt runs it inside `then()`).
- A kept chain is unfinished only while its head is: head and stage share a thread, and
  the head's finish runs the stage synchronously. So the walk reaches a live, unfinished
  head and stops there (a head has no parent).
- No pool task is ever a link of a chain that is cancelled, so a second hazard, present
  on 6.11.3 and on dev, cannot arise: `cancelChain()` reads `nonConcludedParent` under
  the continuation's `continuationMutex`, while a head finishing on another thread
  clears it under the head's (:1043-1045). That is a data race, and if the head's last
  reference goes in that window, a use-after-free. Head and canceller share a thread
  here.

A test (`test_chain.cpp`, "Qt fixed QTBUG-151272") skips before Qt 6.12 and from then on
checks that `cancelChain()` on such a continuation returns. Another, on every Qt,
keeps a stage on a finished, released head and cancels the `KeptChain`: the 6.11.3 hang
made deterministic, which a regression turns into ctest's timeout. `KeptChain` stays
after the fix: cancelling a finished chain does nothing useful, and the rule keeps the
cross-thread race out of reach.

**A Qt bug report** is not needed for the hang, which is reported and fixed. Two drafts
for the owner to file or drop (not filed):

1. A comment on QTBUG-151272, asking for the fix on 6.11:

   > We hit this on Qt 6.11.3 (Linux, GCC 14): `cancelChain()` on a continuation whose
   > head, a `QtConcurrent::run` task, finished before `then()` attached it hangs in
   > `QBasicMutex::lockInternal`, because the head's `QFutureInterfaceBasePrivate` has
   > been freed and the allocator's free-list data makes `m_mutex` look locked. A race
   > between the task and `then()` made about one process in five hang in our test
   > suite. 4a293f8c09 fixes it and is picked to 6.12 only. Could it go to 6.11 as well?
   > Reproducer, hangs every run on 6.11.3:
   >
   > ```cpp
   > QObject context;
   > QFuture<void> chain;
   > {
   >     QFuture<int> head = QtConcurrent::run([] { return 42; });
   >     head.waitForFinished();
   >     QThreadPool::globalInstance()->waitForDone();  // the runnable is gone
   >     chain = head.then(&context, [](int) {});         // runs inside then()
   > }                                                    // the head is freed
   > chain.cancelChain();                                 // never returns
   > ```

2. A new report (Core: Threads), found by reading the code and not reproduced:

   > **QFutureInterfaceBase::cancelChain() reads nonConcludedParent without the lock
   > its writers hold.** `cancelChain()` reads `d->nonConcludedParent` holding
   > `d->continuationMutex`, the continuation's own. The parent writes the field holding
   > its own `continuationMutex`: `runContinuation()` clears
   > `continuationData->nonConcludedParent`, and `setContinuation()` sets it. When the
   > parent finishes on another thread (a `QtConcurrent::run` task, a `QPromise`
   > finished on a worker) while `cancelChain()` runs on a continuation, the read races
   > the write. If `cancelChain()` reads the old pointer, it calls `prev->cancelImpl()`
   > and locks `prev->continuationMutex` on a parent whose last reference the finishing
   > thread may drop meanwhile (after `runContinuation()` returns, the promise or the
   > runnable releases it): a use-after-free. Seen in qtbase 6.11.3 and on dev after
   > 4a293f8c09. A fix might hold a reference to the parent for as long as the link
   > exists, and make the link atomic.

**In the app (Phase 4).** `app::SelectionFetch` (gui-design §4.3) holds the selection's
fetch as one `KeptChain` and tags each restart with a generation; a stage of an older
generation drops its result and counts it. The catalog refresh is §4.5's. Both follow the
chain rules of gui-design §3.4: a kept chain is a head and one GUI-thread stage, only
`KeptChain::cancel()` cancels it, and after a `then(context, …)` stage only a plain
`then` follows.

### 6.5 Result cache

`detail::ResultCache`, on the `Network`'s thread only, for the session: nothing goes to
disk (EX #14). The three data fetches and `UsgsProvider::series` use it; catalog builds
and the update check do not.

- **Keys** are requests, compared with `==` in a linear scan: requests are regular but
  neither ordered nor hashed, and at most 64 entries make the scan cheap. A request for the latest
  data (`FetchOptions::latest`) of a network with an update interval is keyed by its span and not by
  its instants, which are others every minute.
- **Bounds.** What is too old to answer goes first, then the least recently used, by
  `cache_bytes` (256 MiB of estimated size: 1 KiB an entry plus 24 B a sample) and
  `cache_entries` (64). Either bound 0 turns the cache off, as the CLI does. A value
  larger than the whole cache is not kept.
- **What is cached.** A complete success only: a result whose trail has `UnitFailed` or
  `ChainStopped` (`fetch::lost_units`) is not. A request whose range ends within 2
  hours of now is not either (its data is still arriving); a daily request's end is
  the end of its last day in UTC plus 12 h, since UTC−12 is the westernmost offset in
  use. `series` results are always cacheable.
- **Update interval.** A network whose row in `origin_table` has an `update_interval` is not asked
  twice for the same request within it: every complete result is kept, also one whose range
  reaches now, and answers until it is that old (`detail::CacheTerm`). That holds for
  `CacheUse::renew` too, since the service has nothing newer. CO-OPS, USGS, NDBC and GitHub have
  0, which turns the rule off. The selected station's fetch says when its range is the latest one;
  Compare asks for the instants that all its stations share, so there only an equal range repeats.
  What a hit says of newer data (`Fetched::newer_from`) goes by the term that the result was kept for, not by
  that of the request it answers: a range may be over by now, while this result of it is still of a time
  when its last data were to come.
- **Equal requests in flight** are both sent. The result of the one that was asked for later is
  kept, whichever ends first.
- **No copy on the `Network`'s thread.** The job's merge task copies the final value on
  the pool, and only when the cache would keep it (the bounds are read on the
  `Network`'s thread before the task starts). `Finish` inserts a
  `shared_ptr<const Value>`. A hit hands that pointer to a pool task, which makes the
  consumer's own copy there; the copy comes back to the `Network`'s thread
  (`then(network, …)`), which finishes the consumer's promise (`detail::from_cache`).
  So a consumer's head never finishes on a pool thread (§6.4), and a cancel reaches
  the promise and stops there: a cancelled promise gets no result. The pool task holds
  the consumer's future and skips the copy if it is already cancelled when the task
  starts, so a user reselecting through cached stations while the pool is busy pays
  for one copy, not one per reselection; a copy already started runs to its end. If
  adding the copy to the promise throws, the process ends (`qFatal`). If the
  `Network` goes first, the hand-over is dropped and the promise's destructor cancels
  and finishes it, so the parked copy is skipped too.
- **A hit's trail** says what the data says (io warnings, `PartlyAbsent`, `FellBack`),
  not what the first fetch cost: no stats, `Retried` or `CooledDown`.
- **`CacheUse::renew`** passes the cache over for reading: the fetch sends, unless the kept result
  is younger than the update interval. Its result
  replaces the one kept; when it fails, that one stays. The app's Refresh and Retry use it.
- **A hit is as old as its request.** `Fetched::cached_at` is when the value was asked of
  the network, by the `Network`'s clock, since what the service got later may not be in
  it; it is empty for one that has just come. The app's "Updated 2 h ago" is of that time.

### 6.6 USGS site metadata

`UsgsProvider::series(station, options)` fetches every continuous and daily series of
a site (`combined-metadata` by `monitoring_location_id`) for the product picker, as a
`core::usgs::SeriesSet`. A repeated series id fails `DuplicateSeries`.

### 6.7 Station catalogs

**`CatalogBuilder::fetch<P>(options = catalog_options())`** builds a provider's
`io::Catalog<P>` from its station lists, lenient and in the background by default. The
header's `generated` is the build's start, in whole seconds, and its sources are the
lists' URLs.

| Provider | Build |
|---|---|
| CO-OPS | the four station lists (water levels, met, air gap, tide predictions), merged by `io::wire::coops::merge_station_lists`; then each station's `datums.json` (`FullSweep`). A station whose datums failed is kept without a table. A list of no station ("no data", or empty) is `NoData`: lost, never a catalog without its stations |
| USGS | the map series of every site (D33), grouped into sites. Left out and counted: a series with neither a first nor a last date (`series_skipped` `no_period`, decision 45), a site left without series (`station_skipped` `no_series`), a site that repeats a series id (`station_skipped` `duplicate_series`) |
| NDBC | `activestations.xml`: every listed station but the DART-only ones (`station_skipped` `dart_only`, decision 39) |

**`CatalogStore(network, cache_dir)`** loads and refreshes. The snapshot is the
resource `:/mov/stations/<provider>.json.gz` (`data/stations/`, §7.1); the cache is
`<cache_dir>/<provider>.json`. `default_cache_dir()` is
`QStandardPaths::AppLocalDataLocation/stations`; the app and the CLI set the same
organization and application names, so they share it.

- **`load<P>() -> QFuture<expected<Loaded<P>, fetch::Error>>`** reads both on the pool
  and applies `io::choose_catalog`: the cache when it is valid and was generated
  strictly later than the snapshot, else the snapshot. `Loaded{chosen, warnings,
  cache_error}`: a cache that is there but not valid (unparsable, future-dated, another
  provider's) is reported in `cache_error` and ignored. An unreadable snapshot is the
  error, a build fault. The snapshot is read without the clock check
  (`io::parse_station_snapshot`, decision 44); the cache keeps it.
- **`refresh<P>(shared_ptr<const Catalog<P>> current) -> CatalogRefresh<P>`** builds a
  new catalog and decides on the pool whether it replaces `current` (shared, never
  copied; null ends the process). `CatalogRefresh{RefreshStop stop; ProgressView progress;
  QFuture<Refreshed<P>> settled}`: `progress` is the build's, read-only (§6.4); the owner stops a refresh with `stop.cancel()`,
  which cancels the build's job (a Network-thread head, finished or not checked as for
  `KeptChain`), and then `settled` finishes cancelled. It never cancels `settled`; it
  watches its value or its cancel with a `QFutureWatcher` it owns, as
  `app::CatalogRefresher` does, never with `then(context, f).onCanceled(context, g)`:
  Qt 6.11.3 runs `g` on the context while it is being destroyed (`docs/gui-design.md`
  §3.4). `RefreshStop` is move-only and has only
  `cancel()`, so the build cannot be read or chained on. A cancel after the build
  finished stops nothing: the settle runs on, writes the cache, and its outcome
  arrives (§6.4; `docs/gui-design.md` §4.5).
  `Refreshed{expected<Accepted<P>, RefreshProblem> outcome; Trail trail}`, with
  `Accepted{shared_ptr<const Catalog<P>> catalog; optional<io::Error> write_error}`
  made on the pool. A cancelled refresh has no `Refreshed`: `settled` finishes
  cancelled, which the owner observes (`onCanceled`). A failed cache write leaves the
  accepted catalog in use for the session and reports the error. A settle that
  throws is `Failure{OutOfMemory or TaskFailed}` (`fetch::guarded`).

| `RefreshProblem` | The catalog in use stays because |
|---|---|
| `fetch::Failure` | the build failed |
| `Incomplete{failed_units}` | the lenient build lost a unit or a chain of the provider's list, so it is not the whole list. A lost CO-OPS `datums.json` (`DatumsPart`) does not count: the station keeps its table |
| `TooFewDatumTables{current, refreshed}` | CO-OPS only: fewer than half as many stations with datum tables (rounded up); the `datums.json` that were asked answered with no table wholesale |
| `io::RefreshRefused` | `io::accept_refresh`: `NotNewer` (not generated strictly later) or `TooFewStations` (under half the stations, rounded up) |

**A CO-OPS refresh carries the datums forward (decision 89).** Its request is
`CoopsRequest{header, CarryForward{current}}` (`stations build` sends `FullSweep{}`).
`CoopsBind` anti-joins the listed stations against `current`: it asks `datums.json` for a
station new to the catalog, one without a table, and one of the refresh's slice
(`fetch::catalog::refreshes_datums`); every other station keeps its current table and
offered datums (`DatumsRequest::kept`). An asked station whose `datums.json` fails keeps
them too; a new one has none, as a station with `"datums": null`. The slices: a station's
is FNV-1a of its id modulo 6, a refresh's is its UTC day number by Fibonacci hashing
(`floor(6 · frac(d · φ))`), so every machine asks the same sixth on a given day and no
refresh interval, the 30-day staleness age included, returns to one slice every time
(refreshes 1, 30 or 31 days apart cover all six within 8, 11 or 7). Once stage 1 lost a
list, nothing is asked: `ListedStations::lost_lists` is not empty, `DatumsRequest::asked`
is, and `CoopsDatumsSpec` (which `merges_without_data`) returns the listed stations with
their kept tables, so stage 1's `UnitFailed` makes the refresh `Incomplete` without a
`datums.json` sent. Only a lost list does that: `acceptable` leaves `DatumsPart` labels out
of `Incomplete`. Against the 2026-12-16 snapshot a refresh asks 4 lists, the 133 stations
without a table and one slice of the 1,265 with one (195 to 229): 332 to 366 requests,
66 to 73 s at the host's 200 ms spacing, where the full sweep takes 1,402 requests and
about 4 min 45 s (§7.1).

Whether a refresh is due is `io::is_stale` (30 days). Running it at most once per
launch is the app's (Phase 4).

### 6.8 Update check

`UpdateCheck::fetch(ReleaseRequest{optional<EntityTag> etag})` asks GitHub's
`releases/latest` once, in the background, with `RetryPolicy::single_attempt()` and
the stored ETag as `If-None-Match`. `classify_update(result, current) ->
UpdateOutcome` says what the result means for the running version:

| `UpdateOutcome` | When |
|---|---|
| `UpdateAvailable{release, etag}` | the latest release is an update for the running version: newer by core's version order (B23), and not a pre-release unless the running one is |
| `NoNewerRelease{etag}` | it is not |
| `NotModified` | 304: the app keeps the outcome it stored with that ETag |
| `CheckSkipped{why}` | any other failure (403, 404, 429, the network): not an error to show |

The order is SemVer's: 5.0.0-beta.2 < 5.0.0-beta.10 < 5.0.0-rc.1 < 5.0.0. GitHub's
`releases/latest` never names what is marked as a pre-release, so someone on a beta is told
of 5.0.0, but not of the next beta; someone on a development build (5.0.0-dev) likewise. Someone on a release is never told of a pre-release, even
if the mark is missing (`core::VersionNumber::is_update_for`).

The body reader is io's `wire::github::parse_latest_release`; an `html_url` outside
`https://github.com/zcobell/MetOceanViewer/releases/` is `bad_member`. The release
notes are raw server text: Phase 4 shows them as plain text (`Text.PlainText`), never
as rich text (B23).

### 6.9 `describe()`

Errors carry no text below the edge (CD §2.12). The sentences live in fetch
(`mov/fetch/describe.hpp`), Qt-free and the lowest layer both edges link:
`describe(Failure | Error | io::Error | UnitLabel | Warning | io::Warning) ->
std::string`, English only, total over each type. `providers/describe.hpp` re-exports
them and adds `describe(ApiKey)`, which gives `<redacted>`. The CLI adds only its
stable tokens, its `Diagnostic` and the file a message is about (§9.3).

Text from outside (a server's message, a file's contents or name) reaches a sentence
only through `fetch::printable`: C0 controls, DEL and bytes that are not UTF-8 become
`\xNN`; C1 controls and bidirectional marks, embeddings, overrides and isolates
`\u{NNNN}`; a backslash is doubled. A terminal or a label must not act on text a
server sent. Phase 4 still shows the result as `Text.PlainText` only (a gate for the
QML review).

### 6.10 Tides provider (H9, not built)

HE §9.2 with: `core::StopToken` instead of `std::stop_token`; `fetch::Failure` instead
of `ProviderError`; `Value = AtStation<StationId<Harmonics>, TideResponse>`. The work
runs as `QtConcurrent::run(pool, [file, req](QPromise<Result>& p){ … })`, so the
promise is the task's own and `p.isCanceled()` is the stop token; no `Network`, no
gate. The file is a `std::shared_ptr<const core::tide::HarmonicsFile>`, immutable.

---

## 7. Station lists

| Provider | Source | Kept | Count (2026-12-13, §7.1) |
|---|---|---|---|
| NOAA CO-OPS | `type=waterlevels` ∪ `type=met` ∪ `type=airgap` with `expand=details,sensors`, `type=tidepredictions` for the prediction type and the harmonic stations in no other list (D70, GC), then `datums.json` per station | active only (D6): a station that offers nothing is left out, and so is a subordinate prediction station in no other list | 1,398 (2026-12-16, GC; 378 before) |
| USGS | `combined-metadata`, `statistic_id=00011`, `parameter_code=00060,00065,62620,62619` (D33), paged | sites with ≥ 1 such series that has a period of record (D45), ended series included | 16,902 sites (v4: 10,503) |
| NDBC | `activestations.xml` | every listed station but the DART-only ones (D39) | 1,317 (v4: 357) |
| Harmonics (H9, not built) | the user's file | HE §9.2 | — |

Each provider's stations are one catalog (`io::Catalog<P>`, §4.6), in the format of
`docs/station-catalog.md`.

| Topic | Where |
|---|---|
| Building a catalog from the provider's lists | `CatalogBuilder`, §6.7 |
| Which catalog a session starts with; when a refresh replaces it | `CatalogStore`, §6.7; the pure rules, §4.6 |
| The committed snapshots: how they were built, their counts and checks | Appendix B §7.1 |
| `stations build`, `list` and `show` | `docs/cli.md` §4 |

- **Snapshot:** `data/stations/{noaa_coops,usgs,ndbc}.json.gz` (gzipped, D44), compiled
  into `mov_providers` as `:/mov/stations/<provider>.json.gz`, so a catalog exists
  offline. `tools/update_station_snapshot.sh` rebuilds them with `metocean-data
  stations build`, for each release, and refuses a build with under half the
  snapshot's stations unless `--force`.
- **Cache:** `QStandardPaths::AppLocalDataLocation/stations/<provider>.json`, written
  by an accepted refresh. The CLI sets the same organization and application names as
  the app, so both use one directory (N nit).
- **Lookup:** a catalog is loaded once into an id-sorted table and searched by
  `find` (binary search), never re-parsed per lookup (B25).
- **Refresh:** lenient and in the background. CO-OPS carries the datum tables forward
  (decision 89, §6.7): `datums.json` is asked for new stations, those without a table and
  a rotating sixth of the rest, and a station whose `datums.json` fails keeps its current
  table; only a lost station list makes the refresh incomplete, and then no `datums.json`
  is asked. `stations build` keeps the full sweep, where a failed `datums.json` leaves the
  station without a table (N S7). A new catalog replaces the one in use only under §6.7's
  rules, so an upstream outage cannot empty the map.
- **Phase 4, not built (P14):** at startup the app loads the catalog off the GUI
  thread and uses no network. It runs a refresh at most once per launch, when the
  loaded catalog is stale (`io::is_stale`, 30 days), and on the user's request.

---

## 8. The USGS API key and settings

- `ApiKey::make(std::string_view) -> expected<ApiKey, ApiKeyError>`: trimmed, 1–128
  printable ASCII. No `operator<<`, no `std::formatter`; `describe` gives `"<redacted>"`.
  `reveal()` is called in two places: the transport setting the header, and
  `app::SecretStore::write_usgs_key` handing the key to the keychain or the owner-only file.
- **App (Phase 4, W-K; D5, D35):** `app::SecretStore` (docs/gui-design.md §4.12): QtKeychain
  (service `io.github.zcobell.metoceanviewer`, account `usgs-api-key`; the Mapbox token
  `mapbox-token`), every job on the app's keychain thread. Only where no keychain backend
  exists (Linux without a Secret Service; decision 94), the key is stored in plain text in
  `AppLocalDataLocation/usgs-api-key`, created owner-only (0600) on POSIX
  (`io::write_key_file`) and read with the CLI's checks (`io::read_key_file`), as v4 did;
  once the keychain has answered, its errors never fall back to the file. The Settings
  page says which storage is in use. At startup `app::load_usgs_key` reads it; the startup
  waits for the key step's end (at the answer or at 5 s), and the key goes to a sink that
  calls `set_usgs_key` whenever it comes, after the bound too (decision 95).
  The session-only design of revision 1 is withdrawn. An `api_key_invalid` response is
  shown inline; the stored key is not deleted automatically.
- **QtKeychain build:** the overlay port `cmake/vcpkg-ports/qtkeychain` (0.18.0, static,
  release only) against `$QT_ROOT_DIR` (§1.4). Linux needs `libsecret-1-dev` at build
  time; QtKeychain `dlopen()`s `libsecret-1.so.0` at run time.
- **CLI:** `--api-key-file PATH` wins over `MOV_USGS_API_KEY` (N nit). The file is opened
  once, then `fstat`ed on the open handle: a regular file, at most 4 KiB, and on POSIX
  neither readable nor writable by group or others; otherwise a usage error
  (`io::read_key_file`, shared with the app's fallback file). Never `--api-key VALUE`. The
  CLI does not read the app's keychain or key file.
- **Settings:** non-secret settings use `QSettings` in `app`; providers take
  `NetworkOptions` values and never read settings. The harmonics path is
  `tides/harmonicsFile` (HE §9.2).
- **Fixtures and logs:** the cassette recorders (`--record-cassette`,
  `tools/record_cassette.py`) never send a request that carries or names a key and save
  nothing that names one; a test scans every cassette for a key name, ignoring case; a
  test captures all Qt messages during a fetch (`qInstallMessageHandler`) and asserts
  no URL or key appears (L11, N S10).

---

## 9. CLI: `metocean-data`

### 9.1 Commands

`docs/cli.md` is the user guide and lists every option; this is the design's outline.

```text
metocean-data fetch coops   SELECTION --product NAME [--interval 6m|1h|1m|5m|10m|15m|30m]
                            [--datum NAME] --start T --end T -o FILE|- [--format netcdf|imeds|csv|json]
                            [--units metric|english]
metocean-data fetch usgs    SELECTION (--parameter CODE [--sublocation NAME] | --series ID)
                            [--daily --statistic mean|min|max|CODE] …
metocean-data fetch ndbc    SELECTION [--column WSPD,WDIR,…] …
metocean-data stations list   --provider P [SELECTION] [--format text|csv|json]
metocean-data stations show   --provider P --station ID [--format text|csv|json]
metocean-data stations build  --provider P -o FILE|-
metocean-data tides predict   (HE §7.8, H8, not built; through the tides provider)
metocean-data harmonics validate|info|subset|add-computed-datums   (HE §7.8, H8, not built)
metocean-data hwm-stats FILE --units ft|m [--with-intercept] [--breaks a,b,c] [--format text|json]
metocean-data convert IN -o OUT|- [--format …] [--crs EPSG:n] [--stations all|0,3,7] [--cold-start T]
                            [--station-file F] [--kind K] [--variable NAME] [--layer N]

SELECTION := --station ID… | --stations-file F | --bbox W,S,E,N | --near LON,LAT[,KM]
```

Common: `--catalog FILE`, `--partial`, `--timeout SECONDS`, `--dry-run` (planned URLs,
no network, key redacted), `--diagnostics text|json`, `--quiet`, `--api-key-file`,
`--max-samples N`, `--help`, `--version`; `fetch` also takes `--progress[=WHEN]`
(decision 43, docs/cli.md §3).

**CO-OPS product rule table** (Bd SF12; one spelling per observed series):

| `--product` | `--interval` (default first) | `Product` |
|---|---|---|
| `water_level` | `6m`, `1h`, `1m` | `WaterLevel{ObservedLevel{six_minute | hourly | one_minute}, datum}` |
| `predictions` | `6m`, `1h`, `1m`, `5m`, `10m`, `15m`, `30m` | `WaterLevel{PredictedLevel{…}, datum}` |
| `observed_vs_predicted` | `6m`, `1h` | `WaterLevel{ObservedVsPredicted{six_minute | hourly}, datum}` |
| `air_temperature`, `water_temperature`, `air_pressure`, `humidity`, `conductivity`, `salinity`, `visibility` | `6m`, `1h` | `Meteorological{…}` |
| `wind_speed`, `wind_direction`, `wind_gust` | `6m`, `1h` | `Meteorological{wind, …}` plus `WindComponent` selecting one column |
| `air_gap` | none | `AirGap{}` |

Any other pair is a usage error naming the allowed intervals. `--datum` is **required**
for the water-level rows (the API requires one and there is no neutral default; a silent
MLLW would mislabel scripts that expected MSL) and refused for the others.

**Selections and `offered`** (Bd SF12): `--station` and `--stations-file` name stations
on purpose, so a station that is not in the catalog, or whose capabilities do not offer
the request (`core::offered`), is a usage error before any network (exit 2). The USGS
catalog holds only the map's series (D33), so there it decides only for a continuous
request by one of those parameters; anything else is decided by the site's series
resolution at fetch time. `--bbox` and `--near` select **among stations that offer the
request**: the others are skipped with one summary warning; `--near` takes the nearest
offering station; an empty selection is exit 3.

- **Times:** `parse_utc_datetime` forms, end exclusive; v4's `yyyyMMddhhmmss` is refused
  with a hint (v4 read it as local time). USGS `--daily` takes `--start`/`--end` as
  `YYYY-MM-DD` dates, parsed straight to `local_days` for `DayRange::make` (end
  exclusive); core has no instant→day conversion (D34), so a time of day there is a
  usage error.
- **Output formats:** from the extension or `--format`; a mismatch is a usage error;
  `-o -` for CSV, IMEDS and JSON. A daily series to IMEDS is `unsupported_cadence`
  (exit 2, checked before the network).

### 9.2 Execution, output and memory (N S11, S12)

**Structure.** `mov_cli` and `metocean-data` are Qt-free and build in every preset;
`to_command(span<string_view>) -> expected<Command, UsageError>` scans argv itself and
`run(args, Services) -> int` executes a command with no event loop. With the Qt layers
`main()` also links `mov_cli_qt` (`src/cli/qt/`): it makes the one `QCoreApplication`
(with the app's names, so the catalog cache is the app's), a `NetworkRunner` and an
`InterruptWake`, queues `cli::start(args, services, on_exit)` and calls `exec()` once.
`start` hands `fetch` and `stations` to `Services::start_network`; without one they are
the usage error `needs_network`. The tests call `run` and `start` in-process, the
network commands over a `FakeTransport`; the binary has no switch that replaces its
transport.

| Piece (`src/cli/qt/`) | Does |
|---|---|
| `NetworkRunner` (`runner.hpp`) | runs one network command at a time on its thread: makes the command's `Network` (result cache off, §6.5), sets the key, and starts a session |
| `detail::Session` (`session.hpp`) | one command's run: a `QObject` that is the context of its own continuations, so destroying it drops them; `FetchSession` and the stations sessions derive from it |
| the writer queue | a `providers::SerialQueue` the runner owns: outputs and cassettes are written there, one at a time (netCDF-C is not thread-safe), through `run_guarded` (`write_guarded`), so an exception is a diagnostic. Its destructor runs what is still queued, then joins |
| `InterruptWake` (`interrupt_wake.hpp`) | wakes the event loop on SIGINT: a self-pipe watched by a `QSocketNotifier` (POSIX), or an event the console handler sets, watched by a `QWinEventNotifier` (Windows) |
| `RecordingTransport` (`recording_transport.hpp`) | `--record-cassette`: wraps the run's transport and keeps what came back; never records a key (§8) |

- **Stations** run with at most 4 fetches in flight (the origin gates bound the
  exchanges below that). Stations files and the key file are read on the main thread
  before anything starts; `--catalog` is read on the global pool.
- **Memory:** before any network the CLI sums `fetch::estimated_samples` over the
  stations: the range over the finest cadence the request can deliver (CO-OPS: the
  product's interval, a pair two columns, wind three; USGS: one a minute, or one a day;
  NDBC: one row every 10 minutes of 14 columns). Above `--max-samples` (default 2^25,
  about 800 MB at 24 B per sample) it is a usage error suggesting a shorter range or
  fewer stations. CSV, JSON and IMEDS stream into the output file; station netCDF holds
  the table until it is written.
- **Commit:** files are written with the atomic writers; in strict mode any failure
  abandons the output (the target stays untouched). `-o -` is buffered whole and written
  only on success. With `--partial` the output holds what succeeded.
- **EPIPE:** `SIGPIPE` is ignored; a write that fails with `EPIPE` ends the program
  quietly with the exit code it would have had.
- **SIGINT** (Br): the handler only counts the signal and wakes the loop. The runner
  then calls the session's `interrupt()`: it cancels every pending fetch
  (`KeptChain::cancel`, §6.4) and ends the run as interrupted at once. It does not wait
  for the cancelled jobs; they are destroyed with the command's `Network`. When an
  output is being written, the writer stops on the flag (`Cancelled`, the target
  untouched) or commits first, and the write's continuation ends the run. The commit
  is the decision point: the run exits **130 only when the flag is set and nothing was
  committed**, so 130 always means the target is untouched. A second SIGINT ends the
  process from the handler (`_Exit(130)`; Windows: `TerminateProcess`).
- `--timeout` bounds each station's fetch (`FetchOptions::timeout`), or the build for
  `stations build`. Exceeded: `DeadlineExceeded`, exit 1.
- `--dry-run` prints each station's first requests (`S::initial`, `S::targets`) and
  sends nothing: USGS shows its series lookup only, NDBC its first sources and not the
  fallbacks, since the later requests depend on the answers.

### 9.3 Outcome and exit code (Bd SF11, N S11)

Per station the outcome is one of `ok`, `ok_partial`, `no_data`, `failed`; the run adds
`interrupted` and `usage`. The run's outcome is a join, and `exit_code` is an exhaustive
`switch` over it:

| Run outcome (first matching row) | Exit |
|---|---|
| usage error (before any network) | 2 |
| interrupted | 130 |
| strict: any station `failed`; `--partial`: no station has data and one `failed` | 1 |
| `--partial`: a station is `ok_partial`, or one `failed` while another has data | 4 |
| every station `no_data` | 3 |
| otherwise (all `ok`, or `ok` mixed with `no_data`) | 0 |

Mixed data and no-data is success: the output holds the stations with data and a
`no_data` warning names each of the others. In strict mode a run with a failed station
writes nothing (above). With `--partial` a station that failed entirely is a warning
and the output holds the others.

Rendering: `metocean-data: error: station 8729840: window [<begin>, <end>): <describe>`
and `metocean-data: warning: …` on stderr, or one JSON object per line with
`--diagnostics json`. The sentences are `fetch::describe`'s (§6.9); the CLI adds a
stable code to each (`fetch.<error>`, `fetch.<warning>`, `warning.<code>`, …;
`docs/cli.md` §5).

### 9.4 v4 → v5

| v4 (`MetOceanData`, `MetOceanHWMStats`) | v5 |
|---|---|
| `-s/--service NOAA\|USGS\|NDBC\|XTIDE` | `fetch coops\|usgs\|ndbc`; XTIDE → `tides predict` |
| `--station ID` | `--station ID` (validated by `StationId<P>::make`, checked against the catalog) |
| `--boundingbox x1,y1,x2,y2` | `--bbox W,S,E,N` |
| `--nearest x,y` | `--near LON,LAT[,KM]` |
| `--list FILE` | `--stations-file FILE` |
| `--show` | `stations list` |
| `-b/-e yyyyMMddhhmmss` (local time) | `--start/--end` ISO 8601 UTC, end exclusive |
| `-p INDEX` or a `std::cin` menu | `--product NAME` (+ `--interval`) (B24, B25) |
| `--parameter CODE` | `--parameter CODE` [`--daily --statistic`] |
| `-d INDEX` (incl. LWI/HWI) | `--datum NAME`, required for water level, only offered datums |
| `--vdatum` | removed (D32) |
| `-o FILE` (`.imeds`/`.nc`) | `-o FILE` + `--format` (also CSV, JSON) |
| XTide output labeled MLLW whatever happened (B24) | the series meta carries the real datum |
| `MetOceanHWMStats -f FILE`, `-z` | `hwm-stats FILE`, through the origin unless `--with-intercept` (σ with n − 1, D17; uncentered origin R², D25) |

---

## 10. Testing

### 10.1 Pure tiers (core, io, fetch)

- **core:** `split`/`aligned` laws; `DayRange::make` and its bounds; `resolve` and
  `SeriesSet`; every `coops::Product`'s `max_window`, `shape`, datum token in
  `STATIC_REQUIRE` tables; code and id grammars; `registry_quantity`; `offered` truth
  tables; `DailySeries::make`.
- **io:** every reader against recorded fixtures
  (`tests/fixtures/io/{coops,usgs,ndbc,github}/`, each with a `provenance.txt`); the
  depth pre-scan; the content sniff; gzip by magic; the JSON reader's work, counted in
  SAX events; targets byte-exact (minute and second alignment); `Verbatim::make`
  refusing another origin, `http:` and another path; `combine` and `fold` (identity,
  associativity, left bias, unit conversion, `UnitMismatch`, the metas-agree law) and
  `fold_daily`; the catalog round trip and schema, bad and future-dated catalogs; the
  series JSON golden; the daily station netCDF and CSV, and the IMEDS refusal.
- **fetch:** the plans' `initial`/`next` tables (NDBC for given `now`s, month
  spellings; USGS page bounds: empty-with-next, repeated next, non-advancing time,
  page cap); `retry_after` (seconds, HTTP-date against `Date`, clamping); the `policy`
  table; the gate; the machine over hand-written scripts and a seeded generator
  (2,000 toy scripts, 1,000 of USGS resolution then data, 1,000 of CO-OPS lists then
  datums: statuses, transport errors, delays, late completions of aborted ids,
  cancellation and deadline points), checking §5.5's invariants and §5.6's table.
  Virtual time only.

### 10.2 Qt tier with `FakeTransport` (label `qt`)

- **Cassettes:** `tests/fixtures/providers/cassettes/<name>/exchanges.json` lists, in
  order, each request's URL and its answer (status, the headers that matter, a body
  file under `tests/fixtures/`, so the io recordings are reused).
  `FakeTransport` and `Cassette` (`mov::test_providers`, `tests/support/providers/`,
  headers `mov/test/providers/`; shared with the CLI's and the app's tests) replay them. A request the cassette
  does not hold is answered with a refused connection and recorded, so the test names
  it. The test orders the completions (`FakeTransport::complete`), so no timer races.
  Recorded keyless with `tools/record_cassette.py` or `metocean-data …
  --record-cassette DIR` (hidden; `docs/cli.md` §8); `provenance.txt` there has the
  procedure.
- **`mov::test::drive(QFuture<T>, timeout) -> expected<T, DriveError>`** (Br): a
  top-level `QEventLoop` (Catch2's main runs none), quit by a `QFutureWatcher`.
  On timeout it `cancelChain()`s the future and keeps running until it finishes
  (`timed_out`); a future that finishes cancelled is `canceled`. Before returning it
  runs the deferred deletions, and the providers' tests then check
  `Network::live_jobs() == 0`. With `drive_until`, it is the only allowed loop (§2.2).
- **No timing assertions** in this tier: delays only order events; no test asserts how
  long anything took.
- **B23 (N S9):** after an update check and a fetch finish and `drive` returns, the
  transport's `QNetworkAccessManager` has no `QNetworkReply` children and no job is
  alive; under ASan and LSan in the `asan-qt` preset (CI job `sanitizers-qt`).

| Area | Cases |
|---|---|
| Providers (`test_providers.cpp`) | a recorded fetch per provider and product shape; a CO-OPS refusal with HTTP 400, and a 400 that states none; USGS `AmbiguousSeries`; NDBC fallbacks, the October letter, a gzipped year; the update check and its 304; no cassette holds a key |
| Order and partial results (`test_network.cpp`) | completions out of order with the result in plan order; a lenient fetch with a parse error (`--partial`); a timeout ending a hung fetch |
| Cancellation (`test_network.cpp`, `test_job_tasks.cpp`) | **`cancelChain()` on a two-level continuation reaches the job and aborts its exchange; `cancel()` on the continuation does not** (pins §1.5); cancel before send, during send, during a parse, during a merge, after finish; a cancelled fetch never starts its queued exchanges; a destroyed `Network` cancels its jobs before its transport, also with a parse in flight |
| Origin gate | a 429 cools the origin down for every job; background work waits for interactive work |
| Result cache | a hit gives a copy of its own; a lenient result that lost a unit, and a range that ends near now, are not cached; how long a result answers a read and a renewal, with and without an update interval; the latest hour asked for again some minutes later; the later of two equal requests in flight is kept (`test_job_tasks.cpp`, `test_network.cpp`) |
| Clock (`test_forward_clock.cpp`) | moves with the steady clock; forward after a sleep that stopped it; a wall clock set back, set ahead, and ahead and back |
| Secrets | the key goes to USGS only and never into a URL; nothing a fetch logs names a URL or the key (L11) |
| Catalog store (`test_catalog_store.cpp`) | the builds; snapshot or newer valid cache; a future-dated cache and another provider's; every `RefreshProblem`; a failed cache write; a clock behind the snapshot's build; a refresh stopped during the build (the exchange aborted, `settled` cancelled) and after it (the outcome still arrives); a default `RefreshStop`; the current catalog shared, not copied |
| Chains (`test_chain.cpp`) | `KeptChain::cancel` on an unfinished chain (reaches the head) and on a finished one (head untouched), twice, default and moved-from; Qt runs a same-thread stage of a finished head inside `keep()`; a chain kept on a finished, released head cancels and returns (the 6.11.3 hang, deterministic: a regression is ctest's timeout); the QTBUG-151272 check from Qt 6.12; a cache hit finishes on the `Network`'s thread. With the global pool parked (one thread, held by a gate task) so the order is fixed: 50 reselections of a cache hit before any copy cost one copy, delivered once; a hit cancelled before its copy is not copied and gets no result; a `Network` destroyed first cancels and finishes the hit at once and its copy is skipped. Hidden `[stress]` cases, run as the ctest `mov_providers_stress`: a job's chain and a cache hit's, reselected 400 times at random points (0-3 ms apart, some twice in a turn), with no cancelled chain delivering and no job or exchange left |
| `SerialQueue` (`test_serial_queue.cpp`) | high tasks first, each kind in post order; the thread's name; `TaskStop` on a queued task (finished cancelled at once), on its running task (the token), and on a finished task, another's or a gone queue's (nothing); `clear` cancels what is queued and nothing else, and a cleared task's consumer is not called; `cancel_all`; cancel on a task's own future; a task cancelled before it starts never runs; a void task; a task that posts to its own queue; `OnDestroy::drain` runs what is queued, a task posted after `clear` included; `OnDestroy::cancel` cancels it and the running task; a post from another thread during the join comes back cancelled; a self-reposting task lets the join finish; `run_guarded` on a queue and on a pool. Hidden `[stress]` (in `mov_providers_stress`): four threads post 300 tasks each (high and normal) while a fifth calls `clear`, `cancel_all` and `TaskStop::cancel` at random; never two tasks at once, FIFO per poster and priority, every future finished, none with a value cancelled |

The parse and merge cancellations use a toy plan whose tasks spin until released or
stopped. The transport's own edge cases (an abort between a completion's posting and
its delivery, an owned transport destroyed mid-exchange) are §10.3's.

### 10.3 Real transport against a local server (label `qt`)

`tests/providers/local_http_server.{hpp,cpp}`: a `QTcpServer` speaking scripted HTTP/1.1
on loopback (plain http: the redirect rule is "the request's own scheme, host and port",
§6.2, so it is testable there). Cases: inactivity timeout (silent after headers);
`too_slow` (a drip under the throughput floor); abort on cancel (the server sees the
close); `Retry-After` in seconds and as a date with a skewed `Date`; the body cap, raw
and `Content-Encoding` deflate (error 299 → `body_too_large`), and a gzipped 400 that
arrives whole; a redirect to another port, another host or another scheme, and a fourth
same-origin redirect, all refused, and the second server never sees a request;
`User-Agent`, `X-Api-Key` and `If-None-Match` sent as headers, the key never in the URL;
a refused connection; an abort that lands after the completion was posted and before its
delivery (an event filter on the receiver); an owned transport destroyed mid-exchange,
then the deferred deletions flushed (`flush_deferred_deletes`).

### 10.4 Fuzzing (D21)

| Target | Reference law |
|---|---|
| `fuzz_coops_json` (1-byte series prefix) | no crash or UB; an accepted body gives exactly the series' columns, strictly increasing; Missing only where the text had `""`; `read_refusal` is `classify_body`'s `ServiceError` or nothing |
| `fuzz_coops_metadata` | locations valid; tables only through `from_heights`; skipped rows counted |
| `fuzz_usgs_items` (1-byte endpoint prefix) | the next page is none, a `Next` or an `OffsetEcho`, each a `Verbatim` of the USGS origin and the page's endpoint; an `OffsetEcho`'s `offset` and `limit` are the page's features; Missing only for `null`/`""` |
| `fuzz_usgs_paging` (bytes → a sequence of pages) | the unit chain ends within `max_pages`; never follows a repeated link, a link on an empty page, a page that does not advance (N B1), or an offset echo after the chain's first page |
| `fuzz_usgs_catalog` (1-byte reader prefix) | ids pass `StationId<Usgs>` unchanged; `ValidRange` ordered; rows plus `series_skipped` never exceed the features |
| `fuzz_ndbc_stdmet` (1-byte file-kind prefix) | columns equal the recognized header tokens; masked counts plus `MM` words bound Missing; no present sample equals its column's 9-filled value |
| `fuzz_ndbc_active_stations` | the subset is closed: an accepted document rewritten canonically scans to the same attributes. `mov_io_ndbc_xml_reference_tests` (label `qt`) checks the seeds and mutants against `QXmlStreamReader` |
| `fuzz_xml_scan` | events nest within the depth cap and end in `Finished` or an error that stays; an accepted document rewritten from its events scans to the same events; an element skipped leaves the events after its end. `mov_io_xml_scan_reference_tests` (label `qt`) checks the seeds and mutants against `QXmlStreamReader` |
| `fuzz_gunzip` (HE §6.7; 1-byte mode prefix) | output within the cap; only `GzipError`; an accepted body plus a byte is `trailing_bytes` at the old end; compress-then-inflate is the identity |
| `fuzz_json_depth` | the pre-scan's verdict equals a reference depth count; nothing deeper reaches nlohmann |
| `fuzz_station_catalog` | `parse(format(c)) == c` with no warning, and `format` is idempotent |
| `fuzz_rfc3339` | error column inside the text; canonical form re-parses |
| `fuzz_fetch_machine` (bytes → an event script) | §5.5's laws; no step after `Finish` |
| `fuzz_fetch_gate` (bytes → a script of gate calls) | never more than `max_in_flight` per host; starts `min_spacing` apart; nothing admitted during a cool-down; a withdrawn ticket never admitted; each ticket admitted once, in its job's order; background progressing behind interactive work; nothing left waiting that the rules allow |
| `fuzz_retry_after` | `retry_after` is nullopt or at least 1 s; an HTTP-date that parses formats as an IMF-fixdate that parses back to the same instant |
| `fuzz_github_release` | no crash or UB; an `html_url` outside the project's releases is refused |
| `fuzz_to_command` (arguments separated by NUL) | never crashes; a usage error renders without a control byte; parsing twice gives the same command |

### 10.5 Live tier (opt-in, non-blocking; N S13)

Tests of the real APIs carry the label `live` and skip unless `MOV_LIVE_API=1` (§2.2).
They assert **structure only**: a body is read by io's readers, so a changed shape
fails with the reader's error. About 35 requests a run. Why each rule is what it is:
Appendix B §10.7.

| Executable | Checks |
|---|---|
| `mov_providers_live_tests`, `test_live_wire.cpp` | one GET per check through `QnamTransport` (`live::get`): the CO-OPS error envelope; a CO-OPS station list and datums table; a USGS chain of continuous pages that continues by `cursor`; both USGS refusal shapes (OGC, api.data.gov); `activestations.xml` through the subset scanner |
| `mov_providers_live_tests`, `test_live_providers.cpp` | one fetch per provider through a `Network` over the real transport: CO-OPS water level, a CO-OPS refusal, USGS discharge (resolved, then fetched), an NDBC buoy's last day, the update check |
| `mov_io_ndbc_live_tests` | the id case each NDBC directory serves; the month codes of finalized months (§1.3) |
| `mov_live_tests` | the label's plumbing, in every preset (§2.2) |

- **Retries.** `live::get` retries once, 5 s later, a transport failure a later attempt
  may not meet (DNS, connect, a dropped connection, a timeout) and the statuses fetch
  retries (429, 500, 502, 503, 504). The end-to-end fetches rely on the `Network`'s own
  retry policy inside a `FetchOptions::timeout`.
- **Skip or fail.** An origin that stays unreachable is a `SKIP`: the failures above
  after the retry, a CO-OPS gateway failure, a fetch's deadline. A changed shape fails,
  and so do a TLS failure, a refused redirect and the body cap, which would recur on
  every retry.
- **Key.** The optional secret `USGS_API_KEY` reaches the tests as `MOV_USGS_API_KEY`
  (§8). `live::get` sends it to USGS only: a key with any other origin fails the test
  case.
- **Workflow.** `.github/workflows/live-api.yml` runs on `dev-qt` when it is started by
  hand (no nightly run until the owner turns CI on, [release-plan.md](release-plan.md)
  §3), `continue-on-error` and never required. It builds the `live_api_tests` target and
  runs `ctest --test-dir build/dev-qt -L live -V`. It lists every skipped check in the
  run's summary. After a failure it opens **one** issue labeled `live-api` ("Live-API
  check failed"), or comments on the open one, with the run's link.

### 10.6 Coverage

`core`, `io`, `fetch`: the 90 % gate each. Under `coverage-qt`, which the CI coverage
job runs, `src/providers` is held to the 80 % overall floor on its own, so the Qt-free
layers' surplus cannot carry it (87.8 % at P7; the target stays 85 %). `cli` counts
toward the 80 % overall.

---

## 11. Bugs in scope

### 11.1 Plan §1.2 and §1.1

| Bug | Prevention | Test |
|---|---|---|
| B23 `updatedialog.cpp`: inconsistent version order, reply never deleted, unescaped rich text | core `Version`; replies owned by `Exchange`; plain text in the UI (Phase 4) | `[regression][B23]` order table; no reply children and no live job after `drive` (§10.2); Phase 4 plain-text test |
| B24 CLI menu bounds; XTide labeled MLLW; `station(i)` after skips | names; datum from series meta (H8); results keyed by `StationId` | product rule table; a 3-station run whose middle station fails keeps ids aligned; tides datum label |
| B25 `checkIntegerString`; the station CSV re-parsed per line | typed `to_command`; catalog loaded once | `--product 0`, `-1`, `99` are usage errors; one catalog parse for 100 stations |
| §1.1 nested `QEventLoop::exec()` (`noaacoops.cpp:141`, `usgswaterdata.cpp:78`, `ndbcdata.cpp:96`, `updatedialog.cpp:123`), `Generic::delay()` | futures and timers | `no_blocking_calls` gate |
| §1.1 startup GET to google.com | no startup network (P14) | Phase 4 startup test with no network |

### 11.2 Legacy provider bugs

| # | v4 behavior | v5 | Test |
|---|---|---|---|
| L1 | CO-OPS windows share a boundary sample | minute-aligned half-open windows, end − 1 min | targets byte-exact; zero `duplicate_times_dropped` |
| L2 | a later chunk's error overwrites an earlier one | the first failure is reported with its unit | machine scripts |
| L3 | a failing chunk ignored | strict failure or `UnitFailed` | machine scripts |
| L4 | ≤ 3-point series dropped | kept | 1-point fixture |
| L5 | products by combo index; `"wind:speed"` split | `coops::Product`, rule table | `STATIC_REQUIRE`, CLI table |
| L6 | USGS end date + 1 day | the range as asked | targets |
| L7 | USGS zones via the abbreviation table | UTC instants; daily as `DailySeries` | DST fixture |
| L8 | USGS only increasing timestamps kept | left-biased union, `normalize` | out-of-order page |
| L9 | NOAA "present" = 2050; `-999999` datums | `ValidRange`, optional table | catalog fixture |
| L10 | predictions reuse the observed product's datum handling | each `WaterLevel` carries its datum | targets |
| L11 | URLs logged with `qDebug()` | no URL logging; key never in a URL | message-handler capture test |
| L12 | NDBC sentinels: 4 literals, 9999.0 kept, `MM` → 0.0 | exact per-column values, `MM`, else `ParseError` | all-sentinel fixture |
| L13 | minute column by `d[4] == "mm"` | header tokens | pre-2005 fixture |
| L14 | the first file's header for every year | each file's own header | two-era pair |
| L15 | `view_text_file.php` and its 200 "Unable to access data file" | direct files; 404 is absent | wrapper body is a `ParseError` |
| L16 | current year unobtainable | monthly and realtime2 (D8) | NDBC plan table |

---

## 12. Work packages

Built: H0, P1–P10, H1 and H2. Not built: H3–H9 and W-K. What each built package
changed from the scope below is in Appendix B.

Sizes in working days. Every package ends green in CI; the phase ends with
architecture-clarity-reviewer on the whole diff, then documentation-reviewer and
prose-editor.

| WP | Scope | Depends on | Size | Reviewers |
|---|---|---|---|---|
| **H0** | HE §10's H0 plus: the `fetch` layer, Qt Network/Concurrent, the `no_blocking_calls` and `no_ignore_ssl_errors` gates, JSON/zlib include gates, the `live` label, the Qt coverage variant, the doc sync items of §13.3 | — | S (2) | jason-turner, neckbeard-nate, architecture-clarity-reviewer |
| P1 | core: `split`, `aligned`, `DayRange`, `coops`, `usgs` (selectors, `SeriesInfo`, `SeriesSet`, `resolve`), `ndbc`, `Capabilities`, `offered`, `DailySeries`, `registry_quantity`, `GaugeStation::datums` removed | H0 | M (4) | ben-deane (lead), sean-parent, jason-turner |
| P2 | io CO-OPS: targets, body checks, `classify_body`, data/predictions/stations/datums parsers, fuzz | P1 | M (3) | neckbeard-nate (lead), sean-parent, conor-hoekstra |
| P3 | io USGS: targets, `Verbatim`, `parse_rfc3339`, page/series/catalog parsers, unit aliases, error shapes, fuzz (incl. paging); measures the catalog size | P1 | M (3.5) | same |
| P4 | io NDBC: stdmet parser, sentinel table, XML subset scanner, public `gunzip`, gzip sniff, fuzz | P1 | M (3) | same |
| P5a | io station catalog + schema + `docs/station-catalog.md`; JSON series writer (droppable) | P1 | S (2) | same |
| P5b | io daily outputs (D34): SN 1.1 writer and reader for `DailySeries`, `docs/station-netcdf.md` minor bump, CSV overload, `unsupported_cadence` | P1 | M (3) | neckbeard-nate (lead), sean-parent, ben-deane |
| P6 | fetch: errors and labels, `initial`/`next` per provider, `Part`/`combine`, policies, `retry_after`, `Machine`, property tests, `fuzz_fetch_machine`; the provider specs (targets, parsers) move to P7 (§5.7) | P1 | L (6) | bryce-lelbach (lead), ben-deane, neckbeard-nate |
| P7 | providers: the provider specs (`FetchSpec`, §5.7: targets, parsers, merge and finish per provider and stage), `Exchange`, `QnamTransport` (redirects, limits, body cap), `Network` (gates, key, cache, destruction order), `Job`, the providers, catalogs, snapshot resource, update check, `describe`, `FakeTransport`, cassettes, local server, `drive` | P2–P6 | L (7) | bryce-lelbach (lead), ben-deane, neckbeard-nate |
| P8 | fixtures and live job: missing fixtures (curl first, cassettes after P7), compression ratios, gzip member counts, NDBC Oct–Dec codes, `live-api.yml` with the issue step | P2–P4; P7 | M (2.5) | neckbeard-nate, jason-turner |
| P9a | CLI skeleton: `run`, `to_command`, rendering, outcome join, exit codes, output commit and EPIPE, SIGINT, `convert`, `hwm-stats` | H0, P5a | M (3.5) | uncle-bob-martin, neckbeard-nate |
| P9b | CLI `fetch`, `stations`, rule table, `offered` selections, memory bound, `--partial`, `--dry-run`, `--record-cassette`, key file | P7, P9a | M (3.5) | uncle-bob-martin, neckbeard-nate |
| P10 | station snapshots committed | P9b | S (1) | neckbeard-nate |
| H1–H7 | as HE §10 | as HE | ≈ 26 | as HE §10 |
| H9 | tides provider (§6.10) | H4, H5, P7 | M (2.5) | bryce-lelbach (lead), ben-deane, neckbeard-nate |
| H8 | CLI `harmonics …` (after P9a) and `tides predict` (after H9) | H4, H5, P9a, H9 | M (2.5) | uncle-bob-martin, neckbeard-nate |
| W-K | Phase 4: QtKeychain overlay port, keychain/plain-text storage (D35), per-backend check whether a read blocks (it does on Windows and Linux: `SecretStore` runs on its own thread), the key to `Network::set_usgs_key` after a 5 s-bounded read (docs/gui-design.md §4.5, §4.12) | P7 | S (2) | jason-turner, neckbeard-nate, bryce-lelbach |

Waves (∥ parallel): 1 H0; 2 P1 ∥ H1 ∥ P8 (curl fixtures); 3 P2 ∥ P3 ∥ P4 ∥ P5a ∥ P5b ∥ P6
∥ H2; 4 P7 ∥ P9a ∥ H3 ∥ H5; 5 P9b ∥ H4 ∥ H6 ∥ H7 ∥ P8 (cassettes, live job); 6 H9 ∥ P10;
7 H8, then the phase-end reviews.

Totals: provider track (H0, P1–P10) about 44 days of work, tide track (H1–H9) about 31.
Critical paths: H0 → P1 → P6 → P7 → P9b → P10, about 24 working days; H0 → H1 → H2 → H3
→ H4 → H9 → H8, about 21 (H9 also waits for P7, which ends near day 19). Phase 3 ends
when both are done.

---

## 13. Owner decisions, open items and sync items

### 13.1 Recorded (plan §6)

- **D32** NGVD29 at CO-OPS stations dropped; only datums CO-OPS serves are offered.
- **D33** USGS map: instantaneous 00060, 00065, 62620 or 62619, ended series included.
- **D34** USGS daily values: `DailySeries` in memory; SN `time_basis` + `cell_methods`
  (minor bump); CSV writes a `date` column (`yyyy-mm-dd`) in place of `time_utc`;
  IMEDS refuses.
- **D35** USGS key: QtKeychain where a backend exists, else plain text in app-local
  data, as v4.
- **D41** `stations build` writes with `-o FILE|-`.
- **D42** `fetch --units metric|english`; without it the provider's units (§9.6).
- **D43** `fetch --progress` deferred to Phase 4.
- **OI 12** stays open for Phase 6 (§3.6).

### 13.2 New questions

**Q6 (P8, 2026-12-13): CO-OPS refusals now come with HTTP 400** (§1.1). Closed: decided
2026-12-12 as option (a), decision 40 in `docs/rearchitecture-plan.md` §6. A CO-OPS 400
is read for its refusal, so `classify_body` decides as designed (§4.3, §5.3); a
400 whose body states no refusal stays `HttpError{400}`.

None open. The daily CSV column question was decided on 2026-10-09: a daily file names
its column `date`, so a reader cannot take a local day for a UTC instant (D34).

### 13.3 Sync items for other documents (applied in H0)

| Document | Change |
|---|---|
| `docs/harmonics-engine.md` §3, §4, §6.1, §6.5, §9.2 | `std::stop_token` → `core::StopToken`, moved from io in H0 (CD §1.1 rules `std::stop_token` out); `ProviderError` → `fetch::Failure`; `gunzip` is public `io/gzip.hpp`; the tides provider uses `QtConcurrent::run(QPromise&)` (§6.10) |
| `docs/harmonics-engine.md` §6.3 | the JSON depth pre-scan of §4.2 before nlohmann (its `max_depth = 16` is otherwise only checked in the callback, after the lexer descended) |
| `docs/harmonics-engine.md` §7.8, §10 | `tides predict` goes through the tides provider: H8's `tides predict` after H9 |
| `docs/core-design.md` §9.3 | `TimeRange::split` and chunk merging, the USGS daily cadence: resolved here (`split`, `Part`, `DailySeries`); `Temperature` stays deferred; OI 12 deferred to Phase 6; `GaugeStation::datums` removed (§3.3) |
| `docs/station-netcdf.md` | 1.1: `time_basis`, `cell_methods` for daily series (P5b) |
| `docs/rearchitecture-plan.md` §2.1 | the `fetch` layer in the layout and the dependency line |
| `CLAUDE.md` | the layer list in "Build (v5)" gains `fetch` |

---

## Appendix A. Review resolution (revision 2)

**F** fixed as asked; **P** partly, with the reason; **X** not adopted, with the reason.

### bryce-lelbach

| Finding | Status | Where |
|---|---|---|
| B1 move-only exchange handles owned by the job, abort on destruction, fresh id per attempt, completions queued and never after abort, steps from a queue, `~Network` order | F | §6.1, §6.3, §5.5 |
| `Merge` by value, `StopToken`, `on_merged` | F | §5.4, §5.5, §6.3 |
| Fetch deadline in the machine, `now` with every event, exchange clocks from `start`, `--timeout` → 1 | F (reconciled with N S14: no per-exchange deadline, a throughput floor instead) | §5.3, §9.2 |
| One continuation per future; cache filled in the job; ready futures for hits; no shared futures; cache thread, immutability, bound | F | §6.4, §6.5 |
| Stale-result contract: generations; destroyed view model cancels | F | §6.4 |
| CLI SIGINT: `whenAll` over original futures, flag decides 130, serial pool drained, second SIGINT `_exit(130)` | F | §9.2 |
| Lenient: `ParseError` → `UnitFailed`; background refresh lenient | F | §5.6, §7 |
| `drive()` hygiene: cancel on timeout, flush `DeferredDelete`, zero live jobs, no timing assertions | F | §10.2 |
| Nits: stop token with `isFinished`; `promise.start()`; extended ban list; HTTP/2 wording; `CoolDown` step and HTTP-date relative to `Date`; first-failure nondeterminism; one `Network` per process; background priority; Windows handler wording; tides via `QtConcurrent::run(QPromise&)` | F | §6.3, §2.2, §1.4, §5.3, §5.6, §6.1, §9.2, §6.10 |
| Question: does `cancelChain` reach a `QPromise` head on 6.11? | F: **yes**, measured; rule "cancel with `cancelChain()` on the held future", pinned by a test | §1.5, §6.4, §10.2 |

### ben-deane

| Finding | Status | Where |
|---|---|---|
| B1 a plan is a bind | F: stages composed as a bind (USGS), units chained by `next(unit, outcome)` within a stage; reasons given | §5.2 |
| B2 resolution always runs, `ResolvedSeries`, statistic in the daily by-parameter selector | F; built as `resolve` → `Resolved<C>` (§3.7) | §3.4, §5.2 |
| B3 `DailySeries`; `UsgsProvider::Value = variant<TimeSeries, DailySeries>`; SN overload; no IMEDS overload | F | §3.4, §4.7, §6.1 |
| SF4 `Part` monoid, left-biased union in plan order; `NoData` only at `Finish` without failures; all-failed lenient is a failure | F | §5.4, §5.6 |
| SF5 unit rule and metas-agree law | F | §5.4, §10.1 |
| SF6 no sentinel merge unit; `on_merged` | F | §5.4 |
| SF7 totality, fresh ids, factory, one `Event` variant | F (the `Event` variant adopted) | §5.5 |
| SF8 `UnitLabel`, `Failure{Error, optional<UnitLabel>}`, `FetchWarning` variant without text | F | §5.1 |
| SF9 gate keyed by origin; `constexpr policy(Origin, KeyPresence)` | F | §5.3 |
| SF10 `Network` owns the key, USGS origin only | F | §6.1, §6.2 |
| SF11 `RunOutcome` join, exhaustive `exit_code`, order reconciled with N (130 > 1 > 4 > 3 > 0; usage 2 first, before any network), mixed data/no-data is 0 | F | §9.3 |
| SF12 rule table (name, interval) → `Product` + `WindComponent`; one spelling for observed; `--datum` default stated (required); shared `offered`; bbox behavior | F | §9.1, §3.3 |
| SF13 half-open `DayRange`, `covering` refusing non-midnight | F; the P1 review replaced `covering` with `local_days` and no instant→day conversion (§3.7) | §3.1 |
| SF14 optional table in capabilities; `great_lakes` replaced by the facts it gated | F | §3.3 |
| Nits | F | throughout (designated aggregates, `Origin` naming, text-free warnings) |

### neckbeard-nate

| Finding | Status | Where |
|---|---|---|
| B1 USGS page bounds, path-pinned `Verbatim`, empty+next, repeated next, non-advancing time, fuzz invariant | F | §4.1, §5.2, §10.4 |
| B2 user-verified redirects, https same origin, max 3, `ignoreSslErrors` gate; do raw headers follow redirects? | F: **yes, to any origin** (probe) | §1.5, §6.2, §2.2 |
| S3 JSON depth pre-scan; also the harmonics reader | F; harmonics as a sync item | §4.2, §13.3 |
| S4 decompression threshold = body cap, 299 → `body_too_large`, decompressed bytes counted, P8 measures ratios | F (NDBC gz ratios 4.5–6.2 already measured; P8: CO-OPS 3–22, USGS 6–9) | §6.2, §1.3, §10.7 |
| S5 gzip by magic; P8 counts members | F (3 files, then P8's 16: one member each) | §4.2, §1.3 |
| S6 `station_or_system`, retried once | F | §4.3, §5.3 |
| S7 refresh: datums error a warning, < 50 % refused, future-dated cache invalid | F | §7, §4.6 |
| S8 minute/second alignment; targets and zero duplicates asserted | F | §3.1, §4.1, §10.1 |
| S9 real B23 test | F | §10.2 |
| S10 L11 message-handler test | F | §8, §11.2 |
| S11 strict output uncommitted; stdout buffered; EPIPE clean; exit order | F | §9.2, §9.3 |
| S12 station concurrency, memory bound or streaming | F (4 stations; `--max-samples`; text formats stream) | §9.2 |
| S13 live job: one deduplicated issue, one retry, unreachable → skip, shape change → fail | F | §10.5 |
| S14 throughput rule instead of the 120 s deadline | F (reconciled with Br's fetch deadline) | §5.3 |
| Nits: accept-then-cool-down; `unexpected_content` with `Content-Type`; UTF-8-safe truncation; catalog bad-id policy; NDBC case per target; key file `fstat`, 4 KiB, precedence; no keyless retry; one `AppLocalDataLocation`; plain text in Phase 4 | F | §5.3, §4.2, §4.3, §4.6, §4.1, §8, §7, §6.8 |
| PA corrections (predictions span, NDBC monthly pattern, CSV paging, other §1 facts) | F: applied to `docs/provider-apis.md` with "Corrected 2026-10-09" marks | PA §1.1, §1.2, §1.5, §1.6, §2.1, §2.3, §3.1, §8 |

### Owner (2026-10-09)

| Question | Answer | Where |
|---|---|---|
| Q1 NGVD29 at CO-OPS | dropped (D32) | §3.2, §3.6 |
| Q2 USGS map filter | 00060, 00065, 62620, 62619, ended included (D33) | §7 |
| Q3 daily values | (a), with `DailySeries` (D34) | §3.4, §4.7 |
| Q4 key without a keychain | plain text in app-local data, as v4 (D35); session-only withdrawn | §8 |
| Q5 OI 12 | not asked; stays open for Phase 6 | §3.6 |

---

## Appendix B. As built: deviations from revision 2, by work package

A record of what each work package built, where it left the revision-2 design, and
why. §3–§7, §9.2 and §10 describe the code as built, so their tables here add the
reasons and the measurements, and the "§4 says" and "Revision 2" columns quote text
the body no longer holds. §8, §9.1, §9.3 and §9.4 still hold revision-2 text: where a
table here disagrees with it, the table wins, and a header wins over both.

The subsections keep the numbers they had in the body, in work-package order, because
code comments, tests and other pages cite them.

| Work package | Subsection |
|---|---|
| P1 core vocabulary | §3.7 |
| P2 CO-OPS wire formats | §4.8 |
| P3 USGS wire formats | §4.9 |
| P4 NDBC wire formats, `gunzip` | §4.10 |
| P5a station catalog, series JSON | §4.11 |
| P5b daily outputs | §4.12 |
| P6 fetch layer | §5.7 |
| P7 provider specs, the Qt edge | §6.11 |
| P8 fixtures, the live tier | §10.7 |
| P9a CLI skeleton, `convert`, `hwm-stats` | §9.5 |
| P9b CLI `fetch`, `stations` | §9.6 |
| P10 station snapshots | §7.1 |
| GP (Phase 4) provider changes for the app | §6.12 |

### 3.7 As built (P1): deviations from revision 2

After the P1 review (ben-deane, sean-parent, jason-turner):

| Revision 2 | Built | Why |
|---|---|---|
| `DayRange` over `sys_days`, with `covering(TimeRange)` | over `local_days`, bounded by `earliest_day`/`latest_day`; no `covering`; `DayRangeError {empty_or_inverted, out_of_range}` | A day is the station's calendar day, not an instant (D34): core has no instant→day conversion. The bounds (the days `std::chrono::year` names) make `out_of_range` mean the same on every standard library and keep `size()` within a 32-bit `days::rep`. The CLI parses `YYYY-MM-DD` straight to days (§9.1). |
| `split -> std::vector<TimeRange>`, span `milliseconds`, asserted precondition | `split -> Windows`, a non-allocating constexpr random-access view; span `WindowSpan` | Nothing to allocate or throw; the count is exact for the whole int64 line; a span below 1 ms cannot be passed (no assert, no fallback). |
| `aligned(r, milliseconds)` | `aligned(r, WindowSpan)` | Its nullopt now means overflow only. |
| `max_window` returns `days` (CO-OPS) or `optional<days>` over `usgs::Request` | `WindowSpan`; USGS only `max_window(const Continuous&)` | Fed straight to `split`; daily values have no window, so no overload claims one. |
| `std::vector` of observed series, met products and offered datums | `EnumSet<E>` over a `DenseEnum` (`Enumerators<E>::values` checked whole and in order), with `|`, `&` | A vector admits duplicates and makes `==` depend on the order the parser met the sensors. |
| `WaterLevel::datum` a plain `Datum` | `Required<Datum>` (also `Meteorological::interval`) | Leaving the datum out is a compile error on every compiler, not a warning on some; `Product` is not default-constructible. |
| `bool predictions` from the `tidal` member | `coops::Predictions {none, hilo_only, any_interval}` from the `type=tidepredictions` list | Subordinate stations serve only `hilo`, and `tidal` is true at stations with no predictions (§1.1). |
| `datums_offered` "plus STND" | `serves()`: STND and the listed datums with an observed series; the table's datums (or MSL alone) without | The rule is code, not a comment, and matches what the data API answers. |
| one `NotOffered` | `coops::NotOffered {product, interval, predictions, datum}`, `usgs::NotOffered {parameter, statistic, series}` | Narrow per function: neither provider can return the other's reasons. |
| `ResolvedSeries` aggregate (with a `quantity`) and `SeriesInfo` | `Resolved<Continuous|Daily>` holding a `SeriesInfo` (now with `parameter_name`), made only by `resolve`; quantity derived | A resolution cannot be forged or paired with the wrong collection; one struct holds the series fields (no overlap). Resolution's pure decision (exists, collection, Primary) moved into core, so io parses rows and fetch calls `resolve`. |
| `Capabilities<Usgs>::series` a vector | `usgs::SeriesSet` (sorted, unique ids, at most one Primary per parameter and statistic) | `find` by binary search; ambiguity is caught once, where the rows enter. |
| — | `usgs::collection_of`, `usgs::quantity_of` (built through a core passkey, `static_assert` that no registry token starts with `usgs_`) | One rule for "00011 is continuous"; the generic quantity is named next to the registry with no runtime fallback. |
| `ndbc::FileKind` "in precedence order" | `ndbc::precedence(FileKind)` | The precedence is a tested function, not the enumerator order. |
| `Capabilities<Ndbc>` strings | `StationText` | The station's own text type (valid UTF-8, no NUL), which the catalog writes as JSON. |
| `offered(Capabilities<Coops>, …)` | constexpr, noexcept | Its inputs are constexpr; the truth table is a `STATIC_REQUIRE`. |
| the `(name, interval) → Product` rule table and `WindComponent` | not in core | The CLI's spelling (§9.1); P9b builds them in `to_command`. |

Kept: `VerticalDatum::stnd` for the USGS gage datum. STND is defined (datum.hpp, SN
§10.2 "station/gauge datum", io's CF reader mapping "gage datum" to it) as a station's
own local zero whatever the agency calls it; it means something only with its station,
and core never compares or shifts STND across stations (a `DatumTable` is one station's).
A separate token would split one concept by agency and change the SN vocabulary for no
operation core performs; the display name ("station datum", "gage datum") is the edge's,
from the provider.

The USGS `offered` answers over the series set it is given. The station catalog holds
only the D33 map series, so the CLI's `--station` check for any other parameter, or for
any daily series, needs the site metadata of §6.6 rather than the catalog; P9b decides
how.

**For P5b (N5):** the SN writer needs a total mapping from `StatisticId` to the CF
`cell_methods` of a daily series: 00001 `maximum`, 00002 `minimum`, 00003 `mean`, the
other codes of USGS's statistic table where CF has a method (`sum`, `median`,
`standard_deviation`, …), and a fallback rule for the rest. `point` is not a valid
fallback (a daily statistic is not a point value); P5b decides the rule (for example, no
`cell_methods` and the code kept in an attribute) and documents it in SN. Resolved in
P5b (§4.12, SN §16.3): the seven codes with a CF method map to it, and every other code
is refused (`unsupported_statistic`); the code is always kept in `usgs_statistic_id`. No
`cell_methods` would read as `point` too (CF §7.3's default for an intensive quantity).

### 4.8 As built (P2): deviations

P2 built `mov/io/wire/origin.hpp`, `service.hpp`, `body.hpp` and `coops.hpp`, with the
private `mov/io/detail/json.hpp` (the JSON reader) and `detail/coops_json.hpp` (what the
CO-OPS readers keep). Only `src/io/json/` includes nlohmann; the targets and body checks
are in `src/io/wire/`. The facts behind the changes are the 2026-10-15 rows of §1.1,
each pinned by a recorded body in `tests/fixtures/io/coops/` (`provenance.txt`). The P2
review (neckbeard-nate, ben-deane, conor-hoekstra) is folded in.

**The JSON reader.** nlohmann's lexer and parser drive a SAX handler of our own
(`detail::json::parse`), not nlohmann's callback parser: that one erases each discarded
element by scanning its container, which is quadratic (80,000 `{}` in a kept array took
5.1 s). A `Keep` schema names what a format reads; everything else is lexed and skipped
without being built. The one large array of a body is streamed: each element is built,
handed to the reader and dropped. Kept arrays have a cap (a station's sensors: 256), past
which the body is `too_large`. A value knows the byte offset where it starts (the
iterator the lexer reads through publishes its position), so every error has a line and
column; a string's start is exact, but a column *inside* a string (a bad `t`) counts
decoded characters, so it is off when escapes come before it. Rules: the depth pre-scan
(the parser and the reader hold state per open level, so the depth bounds that memory);
a NUL byte anywhere is `not_json` (nlohmann's lexer takes it for the end of the input and
would accept `{…}\0junk`, found by `fuzz_json_depth`); a leading byte order mark is
skipped, by the parsers and `classify_body` alike; a member the format reads that its
object repeats is `bad_member` (members it does not read are not checked); `ctx.stop` is
polled at the first event and every 4096. Work is linear in SAX events, which the tests
count: 300,000 `{}` streamed are 600,000 events; in a member nobody reads they cost the
same and build nothing; as a station's sensors they stop at the 257th; before an error
body's first member classification stops after 2 events.

| §4 says | Built | Why |
|---|---|---|
| `Target = variant<Composed, Verbatim>` in `origin.hpp` | `Origin`, `base`, `QueryParam`, `Composed` only | CO-OPS composes every request; `Verbatim` and `Target` join with their first user (USGS paging, P3). |
| `ServiceError`, `ServiceErrc`, `NoData` in fetch (§5.1) | in `io::wire` (`service.hpp`); `ServiceError` is a class whose `make` trims and cuts the text to 120 B on a UTF-8 boundary; `ServiceErrc` gains `gateway` | io classifies the bodies, so io names the result; fetch's `Error` takes these types (`using io::wire::ServiceError;`, likewise `NoData`, `ServiceErrc`). `gateway` is transient and retried like a 5xx (§5.3). |
| `coops::targets(request, window)`, end sent as `window.end() − 1 min` | `targets(station, product, window) -> expected<WindowTargets, TargetError>`. `WindowTargets = variant<SingleTarget{Series, Composed}, PairTargets{Pair, Composed observed, Composed predicted}>`; `TargetError{TargetErrc reason, TimeRange window}` with `no_whole_minute` and `outside_four_digit_years`. `begin_date` is the first whole minute at or after the begin, `end_date` the last before the end | The unsplit request range is not to hand, so no window can be built from it. A pair is its grid and datum, and both halves are derived from it, so they cannot disagree. The same as "end − 1 min" for minute-aligned windows, and exact for any other. |
| `Series` | `variant<Observation, Prediction, Meteorological, AirGap>`, each datum `Required`; `ProductSeries = variant<Single{Series}, Pair{PairedGrid, Required<Datum>}>` with `Pair::observed()` and `predicted()` | No default series, as core's `WaterLevel` has none. |
| `datum` only for `WaterLevel`; `interval` when not the default | as said; predictions at 60 min send `h`, at 6 send nothing; air gap sends neither | The API ignores both on `air_gap` (recorded), so core's `Met` lost `air_gap` and `Product` gained `AirGap` (§3.2, CD §2.13). |
| `catalog_targets()`: waterlevels, met, tidepredictions | `station_list_target(StationList)` for `water_levels`, `met`, `air_gap`, `tide_predictions`; `datums_target(id)` | The 21 air-gap bridges are in no other list. P5a reads all four. |
| `classify_body(body)` with five message rules | `classify_body(Api, body, content_type)`, `Api {data, metadata}`: markup first; a body that is not JSON is classified by its text; a body whose first member is not `error`, `errorMsg` or `message` is a Payload at once; then `error`, `errorMsg`, or a lone `message`, which is `gateway`. The rule table is one matcher per rule: "No data was found" / "No Predictions data was found" → `NoData`; "Range Limit Exceeded"; the station message; "Wrong Datum" / "supported Datum values" / "There is no … for the station" → `datum_unavailable`; "Wrong Date" / "Wrong Product" / "Invalid type specified" → `invalid_parameter`; else `unknown` | Each recorded refusal of §1.1. Stopping at the first member (N6): on a 1.3 MB station list, 10.7 ms and 2 events against 232 ms and 80,245 events read whole (debug build; most of the 10.7 ms is the depth and NUL scans). JSON that does not parse is a Payload, for its parser to locate the error. |
| `parse_data(body, kind, ctx)` and `parse_predictions(body, ctx)` -> `Read<Part>` | `read_data(body, content_type, Series, ctx) -> expected<variant<Read<io::Part>, NoData, ServiceError>, Error>` classifies (Api::data) and then parses: the one entry point, so no caller parses an unclassified body (the parse alone is `detail::coops::parse_data`, for tests). The series go into P6's `io::Part` (`part.hpp`), whose `insert(TimeSeries)` keys a series by its own quantity | One merge unit for every provider; P2's interim `Columns` was removed when P6 merged first. |
| `v` (or `s`/`d`/`g`) | per product, pinned: water levels and predictions `v` (m, the datum asked for; predictions are `water_level_prediction`); temperatures `v` (degC); `air_pressure` hPa; `humidity` → `relative_humidity` (percent); `visibility` km; wind `s`, `d`, `g` → `wind_speed`, `wind_direction`, `wind_gust` (m/s, degree); `conductivity` `v` in mS/cm; `salinity` `s` in PSU → the registry's new `salinity` (`sea_water_practical_salinity`, unit `1`); `air_gap` `v` (m) → generic `air_gap`, no datum. `t` is exactly `yyyy-MM-dd HH:mm` | Core now converts mS/cm exactly to the registry's S m-1 (a `ConductivityUnit` family, CD §2.2), and `PSU` parses as `1`, so no CO-OPS body warns `unrecognized_unit`. |
| one series per column, each normalized | one time axis and a sample column per quantity, put in order once (`detail::normalize_columns`, shared with the station netCDF readers); one `times_reordered` / `duplicate_times_dropped` / `conflicting_duplicate_times` per event about the product (`coops:wind`), a duplicate conflicting when any column differs | A record is one row; reporting it once per column triple-counted wind. |
| silent fallbacks | none: a generic quantity that does not parse, a datum a quantity cannot take, a column that does not make a series, are errors (`inconsistent_metadata`), each unreachable for the pinned tables and every table row read by a golden test | N1. |
| errors as `ParseError` | two new `ParseErrc`: `not_json` (where nlohmann stopped) and `bad_member` (a member missing, repeated or of the wrong JSON type) | HE's `JsonError` (H5) is the harmonics file's, with its own codes. |
| `parse_stations` → `vector<CoopsStationRecord>` | `StationRecord{GaugeStation<Coops> station; ObservedSet observed; MetSet met; bool air_gap; DatumSet datums}`. Sensors by a pinned name table, status 1 only: Acoustic, Microwave, Pressure, SAE, Backup WL → 6-minute and hourly; Tsunami WL → 1-minute; Conductivity → conductivity and salinity; AIR GAP → `air_gap`; `site`, `Rain Fall`, `ANALOG SENSOR 1`/`2` → nothing. `datums` is `{IGLD85}` at a Great Lakes station (`greatlakes`), else empty. `"details": null` is unknown validity, `"sensors": null` no products: the station is kept. A station left out is counted by reason: `station_skipped` with subject `id`, `name`, `position`, `dates`, `sensors` or `member` and the count | The list's `greatlakes` is how the catalog learns that IGLD is served (§1.1); as a datum set at the leaf, merging the lists is a union. The 1-minute rule is the sensor; P5a may add the `type=1minute` list (§1.1 shows neither is exact). |
| tidepredictions parsed in `parse_stations` | `parse_prediction_stations` → `vector<PredictionStation{id, PredictionType {harmonic, subordinate}}>`; TEC ids (`id`) and other types (`type`) left out and counted | Its records have no sensors or details. P5a maps the type to core's `Predictions`. |
| `parse_datums` → `Read<DatumTable>`, no MSL an error | `parse_datums` → `Read<StationDatums{DatumSet offered; optional<DatumTable> table}>`; no MSL (Great Lakes, `"datums": null`) is no table, not an error; `units` other than "meters" is `FormatError noncanonical_unit`; conflicting heights `inconsistent_metadata`; NGVD29 enters the table but is never offered (D32); `IGLD`/`IGLD85` → IGLD85 | `Capabilities` needs both the table and `datums_offered`, and a station without MSL is ordinary. |
| — | `ReadLimits`: a data record costs one element per column, a station 16 (CD §5), a datums row 1; the body is bounded by `max_text_bytes` | Limits before allocation, as every reader. |

**For P5 (catalog merge across lists).** A station can appear in several lists (water
level, met, air gap). Its capabilities are the union of the records (`observed`, `met`,
`air_gap`, `datums`). Its `GaugeStation` (name, position, validity) is taken from the
first list in the order water level, met, air gap; when a later list disagrees, the
first is kept and a warning names the station.

Regressions in P2 (`[regression]`): L1 (adjacent windows never share a minute, targets
byte-exact), L4 (a one-point series is kept), L5 (wind is three columns), L9 (no 2050:
an ongoing station has no last day), L10 (each half of a pair carries the request's
datum in its own exchange). Fuzz targets: `fuzz_coops_json`, `fuzz_coops_metadata` (both
with inputs up to 1 MiB and a large-body seed), `fuzz_json_depth` (§10.4).

For H5: the harmonics reader can reuse `mov/io/detail/json.hpp` (the schema-driven
parse, the repeated-member check, the depth pre-scan, the NUL rule). Its UTF-8 pass (HE
§6.3 step 3) does not catch a NUL, which is valid UTF-8, so it needs the NUL rule too.

### 4.9 As built (P3 and its review round): USGS

P3 built `mov/io/wire/usgs.hpp` (targets, unit spellings, classification, the page
readers), `Verbatim` and `Target` in `origin.hpp`, and the private
`detail/usgs_json.hpp`; `parse_rfc3339` and the whole-text `parse_date` are core's
(`mov/core/time.hpp`). The readers reuse P2's SAX reader (`detail::json::parse`, Keep
schemas, the depth, NUL and BOM rules, stop polling); only `src/io/json/` includes
nlohmann. The facts are the 2026-10-15 and 2026-10-16 rows of §1.2, each pinned by a
recorded body in `tests/fixtures/io/usgs/` (`provenance.txt`). The review round
(neckbeard-nate, ben-deane) and decision 37 are folded in.

| §4 says | Built | Why |
|---|---|---|
| `Verbatim::make(Origin, pinned_path, url) -> expected<Verbatim, FormatError>` | `-> expected<Verbatim, LinkError {too_long, bad_character, other_origin, other_path}>` (`to_token`); the URL is `base(origin)` then `/` (no port, no user information), the path exactly the pinned one, every byte an RFC 3986 URI character (no `#`, no `[`/`]`, `%` with two hex digits), at most 8 KiB. A page whose link is refused is `FormatError{refused_link}` (a new `FormatErrc`), subject the reason's token and the link | A narrow error at the type; the reader lifts it and keeps the reason. A link that tries to leave is not a malformed body. |
| `usgs::resolve_target(request)` with `computation_identifier` | `resolve_target(Continuous)`, `resolve_target(Daily)`: by parameter `parameter_code` and `statistic_id` (00011 for continuous), by id `id`, never by sublocation (every group's rows say whether the choice is ambiguous); `properties` add `sublocation_identifier` and `web_description`, drop `computation_identifier`; `limit=50000`. New: `site_series_target(station)` for §6.6, with `data_type=Continuous values,Daily values` | `SeriesInfo` has no field for the computation. Unfiltered, a site lists field-measurement rows (UUID ids) and peaks (no statistic). |
| `usgs::data_target(resolved, window)` with `sortby=time` | `data_target(Epoch<Continuous>, TimeRange)` (the whole seconds of the window, `yyyy-mm-ddThh:mm:ssZ`, closed) and `data_target(Epoch<Daily>, DayRange)` (first and last day): one epoch's id (decision 37); `TargetError{TargetErrc {no_whole_second, outside_four_digit_years}, variant<TimeRange, DayRange> window}`; **no `sortby`**; `Endpoint {continuous, daily, combined_metadata}` with `endpoint_of(core::usgs::Collection)` | With `sortby` the API serves only the first page: its next link is an `offset` link that answers 400 "Only the first page of data can be returned when specifying 'sortby'" (recorded). |
| `usgs::parse_items(body, ctx) -> Read<UsgsPage>{Part, next, first, last}` | `read_continuous(body, content_type, Epoch<Continuous>, ctx)` and `read_daily(…, Epoch<Daily>, …)` -> `expected<variant<Read<Page>, ServiceError>, Error>`, classifying first as P2's `read_data`. `ContinuousPage{TimeSeries values, Paging}` with `extent()` computed (`TimeExtent`, first <= last by construction); `DailyPage{DailySeries, Paging}` | The epoch gives the series' metadata (quantity `quantity_of`, label `parameter_name`, unit, the registry's datum) and the daily statistic. A page is one series; P7 inserts it into an `io::Part`. |
| daily pages: "reverses a strictly decreasing page" | Daily values come in **feature-id order**, on a page and across pages (recorded: 26, 27, 22, 28 / 29, 25, 20, 21 / 23, 30, 24). The reader sorts by day and reports only repeated days (`detail::add_dropped_warnings`); a `DailyPage` has no extent | A time order the server never has is not a fault. P7 builds the daily `PageSummary` with no extent (the guard then checks only the count, empty pages and repeated links) and merges the pages by day. 36 years fit one page (§1.2), so a second daily page needs more than 137 years. |
| — | `Paging{features, NextPage next}`, `NextPage = variant<NoNext, Next{Verbatim}, OffsetEcho{Verbatim}>`. A link is checked by `Verbatim::make` first; then a link with `offset` and no `cursor` is an `OffsetEcho` only when its `offset` and `limit` both equal the page's features, and any other such link is `FormatError{unexpected_link}`; every other link is a `Next` | The API adds `offset=<limit>` to every full last page of a cursor chain; followed from a later page it reads the window again from that offset of its start (recorded: page 4 repeats page 2 and links back to page 3, a cycle; PageGuard would fail the unit `no_progress`). **For P7:** follow an `OffsetEcho` only from a chain's first page (where it reads the rest of an offset-paged result, or an empty page) and end the chain on one from a later page. P8's live job (§10.5) should assert that a multi-page chain continues by `cursor`. |
| `value` string or `null`; `qualifier` "counted by text" | `value` a string (`""` Missing) or `null` (Missing); a number is `bad_member`. `qualifier` is null, a string, or an **array of strings** (recorded `["ESTIMATED"]`, at most 256 per sample; more fails the page); each counted as `qualified_samples` (a new `WarningCode`) by text, at most 16 texts per page, the rest under `...`. `approval_status` "Provisional" counts `provisional_samples` (subject `usgs:approval_status`). **For P7:** a fetch sums its pages' warnings by (code, subject) without applying the cap again | PA §1.5 said a nullable string. |
| `numberReturned` not checked | Present, it must equal the features (`count_mismatch`) | A cut or inconsistent page. |
| `usgs::classify_error(status, body)` | `classify_error(body, content_type, ctx)` and `classify_body(body, content_type, ctx) -> variant<Payload, ServiceError>` (no NoData: an empty page is a page), with the caller's limits and stop token. api.data.gov's `API_KEY_INVALID`, `_MISSING`, `_DISABLED`, `_UNAUTHORIZED`, `_UNVERIFIED` → `api_key_invalid`; OGC "time envelope is too large" → `range_exceeded`; `InvalidParameterValue`, `InvalidQuery` → `invalid_parameter`; anything else (`NotFound`, `OVER_RATE_LIMIT`) `unknown`; markup `unexpected_content`. Classifying by the first member is a choice, pinned by a test: an OGC error with `type` first is a Payload, which its parser refuses | The status adds nothing the body does not say; fetch keeps it in `HttpError`. `classify_body` stops at a page's first member (`type`): 2 events. |
| `usgs::parse_series(body, ctx)`, `station_skipped` | `read_series` -> `SeriesPage{vector<SeriesInfo>, Paging}`; `sublocation_identifier` (a `core::usgs::Sublocation`) and `web_description` read; a row that cannot be a series is left out and counted as `series_skipped` (a new `WarningCode`; subjects `id`, `parameter`, `statistic`, `sublocation`, `member`, and for the catalog `station`, `name`, `position`, from an exhaustive switch); `primary` is true only for "Primary"; `begin`/`end` are RFC 3339 instants, stored as the UTC days they fall on. **Validity is advisory:** dates that do not parse or are inverted keep the row with `ValidRange{}` and count `validity_ignored` (a new `WarningCode`) | A row is a series, not a station; a bad date must not hide a series. |
| `usgs::catalog_target(parameters)`, a catalog parser | `catalog_target()` over `map_parameters` (D33) with geometry and the sublocation fields; `read_catalog` -> `CatalogPage{vector<SiteSeries{station, name, location, SeriesInfo}>, Paging}`, a GeoJSON Point `[lon, lat]` (further coordinates ignored, at most 16, more fails the page; null geometry: `position`) | Grouping rows into sites (and `map_default` per site) is the catalog builder's (P5a/P9b), after every page. |
| `io::parse_rfc3339` on core's `DateTimeCursor` | `core::parse_rfc3339` beside `parse_utc_datetime`, one fraction parser (1–9 digits truncated to ms for RFC 3339, 1–3 for `parse_utc_datetime`); the whole-text `core::parse_date(string_view)` for daily dates; the cursor stays in `core::detail`. `T`/`t`, `Z`/`z` or `±hh:mm` required, seconds required, no leap second | RFC 3339 §5.6; the `core_detail_fence` keeps the cursor private. `fuzz_rfc3339` (core) checks that `±hh:mm` names the Z form's instant minus the offset. |
| unit aliases `ft^3/s`, `ft`, `deg C` | `unit_of_measure(text)`: `ft^3/s`, `m^3/s` (combined-metadata), `ft/sec`, `m3/sec`, `Deg` (parameter-codes) by a pinned table, the rest `parse_unit` (`ft`, `degC`, `deg C`, `mph`, `deg`, `uS/cm`, `%` already parse) | The spellings are those of §1.2. |
| `registry_quantity` rows 00010, 00020, 00035, 00036 "after P3 checks them" | added: water_temperature, air_temperature, wind_speed, wind_direction | parameter-codes (2026-10-15): "Temperature, water, degrees Celsius", "Temperature, air, degrees Celsius", "Wind speed, miles per hour", "Wind direction, degrees clockwise from true north". |
| core: at most one Primary series per (parameter, statistic) (`SeveralPrimary`) | decision 37: `SeriesSet` keeps unique ids only and groups Primary epochs by `SeriesKey`; `resolve` returns the key and its epochs that meet the range with their sub-ranges, in precedence order; `AmbiguousSeries` carries `SeriesKey`s; `map_default` (§3.4) | USGS marks every epoch Primary (three water-temperature epochs at USGS-01646500; 233 site-parameters of the catalog have several Primary epochs in one group). |
| fetch: one unit per window | one unit per (epoch, window) in plan order, `epoch_of(request, unit)`; a page whose extent leaves its window is `PagingError{outside_window}` (§5.2) | Checked in the plan's `next`, on every page including the first, rather than by pinning `time_series_id` and `datetime` in `Verbatim::make`: it catches a server that ignores `datetime` on the composed first page too, and needs no parsing of percent-encoded queries. |

**Consequences of decision 37 to note (owner).** USGS-12175000 has two Primary gage
heights without a sublocation, told apart only by `web_description` "Primary" (2007 on)
and "Secondary" (2023 on): one logical series, so from 2023 the "Secondary" epoch wins.
40 site-parameters of the catalog have both a group without a sublocation and named
ones; a request without a sublocation takes the unnamed group (the rule above), which
keeps every group reachable with `optional<Sublocation>` (the review asked for
`AmbiguousSeries` whenever there are several groups, which would leave the unnamed one
unselectable). Some sublocations name a datum (`NAVD88`, `NAVD 88`: 27 rows):
`registry_quantity` still calls 00065 gage height at STND there.

**For P5 (questions, not decided here).**
- A cached catalog shows an active series as ended: `end` is the time of the last
  value, so a series stored with `end` = the day it was fetched looks ended a day
  later. The catalog needs a rule (for example "ended" only when `end` is older than a
  threshold, or no `last` while the series is current).
- Daily validity in local days: `begin`/`end` are the UTC instants of the site's local
  midnight, stored as UTC days, which is the local day west of UTC but the day before
  at UTC+10 (Guam, the Pacific islands). Resolution widens each epoch by a day, so
  fetches are right; a catalog or picker that shows the dates may be a day early there.

**For P4 and the UI.** Every text a warning or error subject carries from a body (a
qualifier, a unit, a refused link, a service message) is raw server text, cut to 120 B
on a UTF-8 boundary: render it as plain text and escape control characters (§6.9).

**For P7.** `wire::usgs::page_rows` and `fetch::usgs::page_rows` are both 50,000: a
`static_assert` in fetch (which sees io) would tie them. Continuous pages carry an
extent; daily and series pages none. A page of 50,000 values is about 14 MB (a full
page recorded at USGS-01485755), under the 64 MiB body cap.

Regressions in P3 (`[regression]`): L4 (a one-sample page is a series), L6 (targets:
the range as asked, closed intervals sent as the whole seconds or days of a half-open
one), L7 (UTC instants across the 2025-11-02 DST change stay on the 5-minute grid, also
written with `-04:00`/`-05:00` offsets through the repeated local hour; daily values are
the dates as written), L8 (an out-of-order page is sorted and reported, not truncated).
Fuzz targets: `fuzz_usgs_items` and `fuzz_usgs_catalog` (inputs up to 1 MiB, large-page
seeds), `fuzz_rfc3339` (core), and `fuzz_usgs_paging` in `tests/fetch` (pages joined by
0xFF, read by io and followed by `fetch::usgs::next` with P7's echo rule).

### 4.10 As built (P4): NDBC

P4 built `mov/io/wire/ndbc.hpp` (the file targets, the standard-met reader, the
station list), `mov/io/gzip.hpp` (`gunzip`) and the private `mov/io/detail/ndbc_xml.hpp`
(the subset scanner), in `src/io/gzip.cpp` and `src/io/wire/ndbc_{targets,stdmet,xml,stations}.cpp`.
The facts are pinned by the files recorded on 2026-10-15 in `tests/fixtures/io/ndbc/`
(`provenance.txt`): station 41002 in 1973, 1996, 1999, 2001, 2005, 2007 and 2019, a
finalized month (January 2026, as served, gzip), the latest month (`Sep/41002.txt`),
`realtime2`, 42040 during Tropical Storm Arlene (999.0 hPa), the CGI wrapper's error body,
and `activestations.xml` (trimmed, and whole).

| §4 says | Built | Why |
|---|---|---|
| `ndbc::file_target(source)` | `file_target(Station, File) -> expected<Composed, TargetError>`, `File = variant<Historical{year}, Monthly{year_month, MonthSpelling}, LatestMonth{month}, Realtime{}>`; `MonthSpelling {letter, decimal}`; `TargetErrc {year_out_of_range, month_out_of_range}` (names spell years 0000–9999); `month_directory`, `month_code`, `kind(File)`; `active_stations_target()` | io cannot name fetch's `Source` (fetch is above io). P7 maps it: `Historical` and `HistoricalLastYear` to `Historical`, `Monthly` to `Monthly{…, letter}`, `MonthlyDecimal` to `Monthly{…, decimal}`, `MonthlyLatest` to `LatestMonth`, `Realtime` to `Realtime`. |
| `ndbc::parse_stdmet(text, kind, ctx)` | that, and the entry point `read_stdmet(bytes, content_type, kind, ctx) -> expected<variant<Read<Part>, ServiceError>, Error>`: gzip by magic, the size cap, the markup sniff, then the parse | One call for a body as received, as CO-OPS's `read_data`; no caller parses a body it has not inflated and sniffed. |
| — | `max_stdmet_bytes` = 64 MiB: a body's text, inflated or not, is at most `min(ctx.limits.max_text_bytes, max_stdmet_bytes)` | The largest files measured (2026-10-16) are 10-minute years: `44013h2024` inflates to 4,735,745 bytes, `41002h2019` to 4,509,358; realtime2 files are about 0.3 MB. The context's default (1 GiB) is no cap for a bomb. |
| `gunzip(bytes, max_out, StopToken) -> expected<string, SyntaxError>` (HE §6.5) | `-> expected<string, GunzipError>`, `GunzipError = variant<GzipError{GzipErrc, offset}, Cancelled>`, `GzipErrc {not_gzip, corrupt, truncated, extra_member, trailing_bytes, too_large}`; `has_gzip_magic`. Each step feeds at most 1 MiB of input and takes at most 1 MiB of output (from 64 KiB, growing with the output); `stop` is polled before each. The output never holds more than `max_out + 1` bytes; its capacity may be larger by the string's growth (below twice the size in libstdc++, libc++ and MSVC's STL). `Z_MEM_ERROR` throws `bad_alloc`; any other initialization failure, or `Z_STREAM_ERROR`, is a `logic_error` | `SyntaxError` is H5's and not built; H5 maps the narrow error to it (`too_large` to `size`, the rest to `gzip`). A stop is not a gzip error. `extra_member` is told apart from `trailing_bytes` for P8's member count. An exact allocation bound would need a buffer the parser cannot take as a `std::string` without copying it whole, which costs the same peak; reserving from the ISIZE trailer was not measured to help and trusts a field the input writes. |
| — | `ParseErrc::bad_gzip` (appended): a gzip body that does not inflate, at line 1, column the byte offset into the body, context the reason | `read_stdmet` returns `io::Error`; `too_large` stays `too_large`. |
| A units row disagreeing with the column's family "is a ParseError" | `FormatError{noncanonical_unit, "<column> <unit>"}`; a unit of the right family is kept as written (knots stay knots) | A unit is meaning, not syntax; the subject names both. |
| Units "without one, historical defaults (`mi` for `VIS`)" | NDBC's documented units, whatever the file kind: `VIS` `nmi` ("Station visibility (nautical miles)", https://www.ndbc.noaa.gov/faq/measdes.shtml); a units row always wins; one unit per column in the table, no file-kind case | Review round: the measurement descriptions are the only source that names the unit of a file without a units row (the one-line headers before 2007). Open item: the 2019 historical file's units row says `mi` (2007's and every monthly and realtime file's say `nmi`); it is read as written. Not a question for now. |
| Missing: the listed values, counted with the column as subject | matched by value (`99`, `99.0`, `99.00` alike); subject `ndbc:<token as written>` (`ndbc:BAR`); `MM` not counted | 999.0 hPa (Arlene, 2005-06-11) and 99.0 °C stay data. `MM` is the realtime files' documented marker, not a legacy sentinel. |
| — | Unknown header tokens are skipped (`skipped_variable`, subject the token); a quantity named twice (`WD` and `WDIR`) is `FormatError{duplicate_quantity}`; the drifting-buoy layout (`hhmm`) is `missing_header` | A new column does not break the parse; a header that would key two columns alike does. |
| — | Lines after the header that start with `#` are comments (`header_line_skipped`, subject the first) | NDBC: "non-data lines begin with '#'… comment lines". |
| — | Every recognized column is in the part, all-Missing ones included; a header without rows gives empty columns | The columns are the header's (the fuzz law); a caller drops empty series if it wants. |
| Order: "realtime2 is newest first; a strictly decreasing file is reversed in one pass, anything else goes through `normalize`" | a `realtime2` file whose times never increase (`ranges::is_sorted(times, greater{})`) is put in time order by the stable sort of `normalize`, which keeps the rows of one time in file order, without a reorder count; every other file goes through `normalize` as it is | Review round: only realtime2 is written newest first, so elsewhere a descent is a fault and is reported; a repeated time in a newest-first file is reported as the one duplicate it is, with no reorder count. Of rows with one time the first in the file wins (the owner's rule, plan decision 30.3). |
| `ndbc::parse_active_stations(text, ctx) -> Read<vector<NdbcStationRecord>>` | `read_active_stations` → `StationRecord{GaugeStation<Ndbc> station; Capabilities<Ndbc> caps; Feeds feeds}`, `Feeds{optional<bool> met, currents, water_quality, dart}` (absent on the 48 TAO buoys); validity unknown and ongoing; skipped by reason `id`, `duplicate`, `position`, `elevation`, `text`, `feeds` | What P5 needs for `CatalogEntry<Ndbc>`, plus the feed flags for its filter. Station names, owners, programs and warning subjects are the server's raw text after entity decoding (`&lt;b&gt;` is `<b>`): the UI renders them as plain text (`Text.PlainText`), never as rich text. |
| The scanner's subset | as §4.5, made exact in `ndbc_xml.hpp`: version 1.0, encoding UTF-8 or none; names `[A-Za-z_][A-Za-z0-9_.-]*` not starting `xml` (no namespaces); a literal tab, CR or LF in a value is refused (XML would turn it into a space); references of at most 6 hex or 7 decimal digits; 64 attributes per element; a station costs 16 elements of `max_elements`. Errors are `corrupt_record` at the offending byte. | Each rule keeps an accepted text's meaning identical under any XML reader. |
| `qt` test with `QXmlStreamReader` over the fuzz corpus | `mov_io_ndbc_xml_reference_tests` (label `qt`): the recorded lists, the fuzz seeds, and 20,000 mutants of four documents; whatever the scanner accepts, `QXmlStreamReader` accepts with the same root and station attributes. The mutation pieces and seeds include a DTD with an entity, `&#0;`, `&#xD800;`, `&#x110000;`, a NUL byte, a prefixed attribute and a namespace declaration. The fuzz target adds closure: a canonical rewrite of an accepted document scans to the same attributes. | The reference runs where Qt is; the fuzz law runs everywhere. |

Facts found on 2026-10-15 and 2026-10-16 (also in §1.3 and PA §3):

- **Ids (owner decision 2026-10-16, plan decision 38).** `activestations.xml` lists 36
  stations with four-character ids (35 Marine METAR platforms such as `katp`, and `cwci`)
  and 18 with seven digits (14 DART buoys, three buoys such as `4403585`, a Saildrone,
  `1801589`). Core's NDBC id is now `^[A-Z0-9]{4,7}$`, so all 1354 stations are records.
  Live (2026-10-16), the case rule holds for every length: `historical/stdmet/eb01h1970.txt.gz`
  200 and `EB01h1970.txt.gz` 404; `realtime2/KATP.txt` and `CWCI.txt` 200, `katp.txt`
  404; `realtime2/4403585.txt` 200. No four- or seven-character id has a monthly file in
  `Aug/` or `Sep/`, and none of seven digits a historical one; the targets are unchanged.
  A seven-digit monthly name (`{id}{m}{yyyy}`, `440358512026`) does not say where the id
  ends; no such file exists.
- **DART.** NDBC serves DART buoys their water-column height only: `realtime2/{ID}.dart`
  and `historical/dart/{id}t{yyyy}.txt.gz`, never standard met (21414: `.txt` and
  `h2025` 404, `.dart` 200). The 41 with `dart="y"` are five-digit ids; the seven-digit
  DART buoys (`3202520`, `5401000`, …) have `dart="n"` and no file in `realtime2/` or
  `historical/dart/`; 35 DART buoys in all have every flag "n". v5 reads standard met
  only, so a DART buoy carries the feeds the list gives it and nothing more; whether the
  map shows stations without a standard-met feed is P5's filter.
- The `met` flag is not a promise: 41002 and 42040 have `met="n"` and serve standard met
  files. P5 should not filter the map on `met` alone.
- `TIDE` is feet above or below MLLW (NDBC's measurement descriptions); the parser gives it
  `water_level` with datum MLLW (§3.6).
- The CGI wrapper now answers a missing year with HTTP 404 and the same body "Unable to
  access data file". v5 never asks it; the body is `missing_header` (L15).
- The 1999 file's rows end in CRLF and its header in LF; the 1996 file writes `.7`;
  monthly units rows write `MWD` as `deg`; `realtime2` writes `PTDY` signed (`+1.3`,
  `-0.0`).

Sync item for P7: fetch's `ndbc::month_token` and io's `month_code` spell the same codes;
the plan should use io's and drop its own. (Done after P10: `month_token` is gone.)

Test items for P7 (the provider, through fetch), named here because io cannot reach them:

- **`ndbc_two_eras_merge` (L14):** a fetch over 1999 and 2019 merges two files whose
  headers differ (no `TIDE` in 1999; `VIS` `nmi` by default against 2019's `mi`, converted
  to the first part's unit) into one series per column.
- **`ndbc_no_wrapper` (L15):** every request a fetch sends, the fallbacks included, is a
  direct file under `/data/`; none names `view_text_file`.

Regressions in P4 (`[regression]`):

- L12: the 1999 row missing everywhere, `MM` never 0.0, 9999.0 masked, 999.0 hPa kept
  (Arlene 2005 and the January 2026 monthly file's 2026-01-31 23:30 row).
- L13: v4 cut each row's date at fixed character offsets (13 or 16 bytes, chosen by the
  first file's fifth header word; `ndbcdata.cpp:186`). Tested with rows of irregular
  spacing and one-digit fields.
- L14 and L15: unit checks of the parser and the targets, plus the P7 items above.
- L16: the monthly and `realtime2` targets; the October–December letter codes stay
  unverified, and the `live` probe `mov_io_ndbc_live_tests` checks them once a late month
  is a finalized monthly file.

Fuzz targets: `fuzz_ndbc_stdmet` (also: no present sample equals its column's 9-filled
value), `fuzz_ndbc_active_stations`, and HE §6.7's `fuzz_gunzip` (§10.4).

### 4.11 As built (P5a): deviations

P5a built `mov/io/station_catalog.hpp` (the model, the reader, the writer and the load and
refresh rules), `mov/io/wire/coops_catalog.hpp` (the CO-OPS merge of §4.8),
`mov/io/series_json.hpp`, and the private `detail/json_write.hpp` (strings, numbers, dates)
and `detail/station_catalog_text.hpp` (the tokens and the rounding the reader and writer
share). The specs are `docs/station-catalog.md` and `docs/series-json.md`, with
`docs/schemas/station-catalog-v1.schema.json` and `docs/schemas/series-v1.schema.json`.

| §4.6, §4.7, §7 say | Built | Why |
|---|---|---|
| `"datums":{"reference":"STND","heights_m":{…}}` | `"datums":{"MHHW":0.195,…}`: meters above the station's MSL by datum token, MSL omitted (absent or 0), and `datums_offered` beside it | The harmonics format's convention (HJ H6) and `DatumTable`'s pivot: a height reads back exactly, where a STND reference would be rebased on every read. The example of §4.6 also left out the offered datums, which `offered()` needs. |
| `read_station_catalog(bytes, ctx)` | `parse_station_catalog(text, now, ctx)` and `read_station_catalog(path, now, ctx)`; `catalog_of<P>(Read<StationCatalog>)` gives `FormatError{wrong_provider}` | io's names (`parse_x` text, `read_x` file); the future-dated rule needs a clock, passed in so the reader stays pure. A cache of another provider is the third invalid-cache case of §7. |
| provider dispatch | `detail::catalog::CatalogKind`, a variant of the provider tags, with the block names in one table shared by the reader and the writer; dispatch by `visit` | No index arithmetic or `default:` to keep in step with the variant (P5 review). |
| `Catalog<P>` | a class built by `make` (sorted by id, `DuplicateStation` otherwise), with `find` by binary search; `CatalogHeader{generated, sources}`, `CatalogEntry<P>{station, caps}` | A catalog with a repeated station cannot exist, and the id-indexed table of §7 (B25) is the catalog itself. |
| "a bad id is an error" | so is an id that `StationId<P>::make` would rewrite (spaces, a lower-case USGS agency or NDBC id) | One spelling per station in our own format. |
| version gate "as SN §13" | and a reader refuses unknown members and tokens in a file of its own minor or older (`bad_member` at them); a newer minor counts them (`newer_content_ignored`, a path per place) | A misspelt optional member would otherwise read as its default. It needed `Keep::unknown_names` in `detail/json.hpp`: an object keeps the members its Keep does not name, by name, as leaves, at most `Keep::max_unknown` (64) of them, past which it is `too_large` (P5 review: the repeated-member check compares a key with the members kept, so an unbounded object was quadratic). |
| deterministic numbers | the reader rounds positions and heights to the writer's grid as well | Then `parse(format(c)) == c` for every catalog the reader returns, which `fuzz_station_catalog` checks, and `format` is idempotent. |
| `FormatError{future_dated}` | as said, after the duplicate-id check; the order of all checks is the spec's §8.3 (format and version first, whatever the member order, so stations are decoded while streaming and their first failure is reported after the header) | The same file always gives the same error. |
| "date sanity" | dates and timestamps exact and real, years 0000–9999, `first <= last`; no rule ties a station's dates to `generated` | A station listed with a future `established` date would otherwise fail a whole refresh. |
| merge policy (§4.8) | `wire::coops::merge_station_lists(CatalogLists)`: union of capabilities; the first list's name and position, compared as a catalog holds positions (rounded); validity the join of the records' ranges; one `station_lists_disagree` (a new `WarningCode`, with `newer_content_ignored`) naming the first station that disagrees and counting them; predictions from the tide-prediction list's type (a station listed there twice with different types keeps the first and disagrees); a station that offers nothing left out (`station_skipped` `no_active_sensor`, decision 6); `with_datums(entry, StationDatums)`. Tested on recorded overlapping lists (252 of 302 water-level stations are also met stations; on 2026-10-16 none disagreed) | Pure, so the CLI's `stations build` and the app's refresh share it. The USGS grouping of series rows into sites and the NDBC entries are P3's and P4's (their parsers) or P9's. |
| `CatalogStore` (§6.7, §7): startup choice, 30-day staleness, the 50 % rule | the rules as pure functions next to the type: `choose_catalog` (the cache only when strictly newer), `is_stale` (`catalog_max_age`, 30 days), `accept_refresh` (generated strictly later, else `NotNewer`; at least half the stations, rounded up, else `TooFewStations`) | Tested without files or Qt; the store (paths, files, the fetch) stays P7's. |
| `stations-v1.schema.json`, "checked in format-compliance" | `station-catalog-v1.schema.json` and `series-v1.schema.json`; `tools/check_json_schemas.py` (the schemas, each fixture's schema verdict from `tests/fixtures/io/station_catalog/cases.txt`, the specs' worked examples equal to the goldens) runs as the ctest `json_schemas` and in `format-compliance`; `jsonschema` 4.26.0 is pinned in the dev image and, with hashes, in `tools/compliance/requirements.txt` | The test skips (exit 77) where the package is missing (the OS matrix); the dev image and the compliance job have it. |
| decision 37 (after P3) | a USGS series row gains `sublocation` and `description` (optional, absent when empty; 1.0 amended in place, it has not shipped); the rows are written by parameter, statistic, sublocation, the day the epoch begins, then id; `inconsistent_metadata` is only a repeated series id (several Primary epochs, overlapping or not, are legal); the series JSON writes a series' `sublocation` (given beside a table as `ColumnSublocation`s, and in `DailyAtStation`) | The catalog stores the epochs; the grouping is `SeriesSet`'s. Neither `TimeSeries` nor `DailySeries` carries a sublocation, so the writer takes it beside them. |
| series JSON (§4.7) | `format_series_json` / `write_series_json` over a `StationTable` and over `DailyAtStation` (a station, its `DailySeries` and an optional sublocation), returning `expected<…, FormatError>` (a label or unit text that is not UTF-8 or holds a NUL is `bad_encoding`, checked before anything is written); one station per line, streamed in 64 KiB chunks; a station holds its `time` (or `date`) axis once and its series their `value` arrays; `provider`, `label`, `unit` (udunits text) and `datum` absent when unset; `lon`/`lat` and values in shortest round-trip form; times with milliseconds; `status` only with a Dry sample | The CSV export's streaming; the station netCDF's vocabulary; the axis once per station as `StationTable` pools it (P5 review), 27 bytes per time saved for each further column. Write-only. |

### 4.12 As built (P5b): the daily outputs

P5b built the daily file of the station netCDF format, version 1.1 (`docs/station-netcdf.md`
§16, the spec; §13 the version), the daily CSV and the IMEDS refusal. The daily values travel
as P5a's `io::DailyAtStation` (a `FileStation`, a `DailySeries`, an optional sublocation), which
the review round moved with `ColumnSublocation` from `series_json.hpp` to
`mov/io/daily_at_station.hpp`: every writer takes it, none includes another writer's header, and
core has no operation over it.

| §4.7 says | Built | Why |
|---|---|---|
| `write_station_netcdf(path, span<const AtStation<FileStation, DailySeries>>, options)` | `write_station_netcdf(path, span<const DailyAtStation>, options, now)` and `validate_station_netcdf(span<const DailyAtStation>, options)`; one data variable per file (every series of the first's quantity, label, unit, datum and statistic, else `inconsistent_metadata`; one per station) | `DailyAtStation` carries the sublocation (decision 37), which the file keeps in a `sublocation` variable. A station has one time axis (SN §2.2), and a site's other statistics or sensors have their own days |
| `time` at 00:00 with `time_basis`; `cell_methods = "time: <mean\|minimum\|maximum\|point> (interval: 1 day)"` | `time` unchanged in encoding (ms at each day's 00:00) with `time_basis = "local_calendar_day"`; `time:bounds` naming `time_bnds` (each day's cell); `cell_methods = "time: <method>"` from `io::daily_cell_method`; `usgs_statistic_id` | CF §7.3 asks for bounds with any method but `point` (cfchecks warns without them); CF §7.3.2's `interval` is the spacing of the source data, not the cell; `point` is no daily statistic (N5) |
| the fallback rule (N5) | total: `daily_cell_method(StatisticId) -> optional<CellMethod>`, an enum with a constexpr `to_string`: 00001 maximum, 00002 minimum, 00003 mean, 00006 sum, 00007 mode, 00008 median, 00009 standard_deviation, through named `StatisticId` constructors core gained (`sum`, `mode`, `median`, `standard_deviation`), so the table has no failure path; any other code refused (`unsupported_statistic`, a new `FormatErrc`), checked once where the daily values become a table (the writer's `DailyColumn` carries the resolved method) | CF has no method for the others (percentiles, N-day means, tidal extremes, AM/PM, the value at a time of day, skewness) or one with another unit (variance); a file without `cell_methods` would read as point values |
| — | the statistic decides: a daily sum or standard deviation converts to the canonical unit by scale only (an offset is `noncanonical_unit`); the sum of a temperature is `unsupported_statistic`; a standard deviation of any temperature, registry or generic, is `units_metadata = "temperature: difference"` | the values are not on the unit's scale (CF Appendix E); a sum of temperatures means nothing |
| the reader returns a daily file as `DailySeries` | `read_daily_station_netcdf(path, which, ctx[, options])` -> `Read<DailyStationFile>{vector<DailyAtStation>, DailyOrigin{version, layout, statistic}}`; `V5Origin` gains `optional<DailyBasis{statistic}> daily` (engaged for a daily file), which `inspect_station_netcdf` reports; `read_station_netcdf` refuses a daily file (`unsupported_cadence`, subject `local_calendar_day`) and `read_daily_station_netcdf` a file of instants (subject `instant`), and both, with `inspect_station_netcdf`, refuse a `time_basis` they do not know (subject `time:time_basis`, SN §13's must-understand rule); a time that is not 00:00 is `time_not_midnight` (a new `FormatErrc`) | `StationFile` holds a `StationTable` of instants; a second entry point keeps the two kinds of time apart in the types, and a daily origin has no optional statistic |
| CSV: a `DailySeries` overload, time cell `yyyy-mm-dd` | `format_csv` / `write_csv` over `span<const DailyAtStation>`: `date` in place of `time_utc`, and `statistic` and `sublocation` after `datum` | without them a daily maximum and mean, or two sensors of a site, give identical rows |
| IMEDS has no overload; the CLI reports `unsupported_cadence` | `format_imeds` / `write_imeds` over `span<const DailyAtStation>` are `= delete` (decision 34), and `mov/io/export_format.hpp` has `ExportFormat` and a constexpr `accepts_daily(ExportFormat)` for the CLI and the UI, which report `unsupported_cadence` | a compile error is the strongest refusal; no caller writes every format through one generic visit, so no run-time overload is kept |
| SN 1.1 | every file is written as 1.1; 1.0 files read as before; a 1.0 reader refuses a daily file (`dimension_mismatch` on `time_bnds`) rather than read days as instants | SN §13 |

Compliance: the three canonical daily files pass IOOS `cf:1.11`, cfchecks and the xarray check;
the incomplete one needs three waivers, all about `time_bnds` with `_FillValue` (SN §16.6).
`tools/cf_waivers.txt` now takes cfchecks WARN lines, every waiver is scoped to the files it
names (`<file stem>: <finding>`), and a nonzero cfchecks status passes only as the warnings-only
status of the waived warnings. The structure fuzzer makes one v5 template in three a daily file,
one of those in two with `sublocation` rows (core-design §7.5).

### 5.7 As built (P6 and its review round): deviations from revision 2

P6 built the fetch layer before P2–P4 merged, so its machines were tested with toy
specs and with test specs over the real plans; the provider specs came with P7 (§6.11).
§5 describes the result.

| Revision 2 | Built | Why |
|---|---|---|
| `using io::wire::Origin`, io's `ServiceError`, `NoData` | as said: since P2 merged, `mov::fetch::Origin`, `ServiceErrc` and `ServiceError` are using-declarations of io's (`mov/io/wire/origin.hpp`, `service.hpp`); `fetch::NoData` is fetch's own (a fetch whose every unit was absent), distinct from `io::wire::NoData` (one body that said "no data"); `classify(ServiceErrc)` in `policy.hpp` says which refusals are retried (`station_or_system` once, `gateway` as a 5xx) | P2 was merged after P6, which declared shape-identical provisional types until then. |
| `Send{id, io::wire::Target, priority}`, `Parse{id}` | `Send<Target>{id, target, origin, priority}`, `Parse<Target>{id, target}`; `Target` is the spec's | The machine is generic over a spec, so it neither knows io's targets nor parses. The origin rides along for the gate; the parse step carries its target. |
| `initial(request, now) -> vector<Unit>`, `next(unit, outcome) -> optional<Unit>`, `UnitOutcome = variant<Parsed<Part>, Absent>` | `FetchSpec` (`steps.hpp`): `initial -> expected<vector<Unit>, Error>`; `targets(request, unit)`, at least one (a unit with none fails `UnitWithoutExchanges`); `origin(target)`; `label`; `next(request, unit, UnitOutcome) -> expected<vector<Unit>, Error>`; `into_part(Received<Parsed>)`; `has_data(Part)`; `merge(const Request&, vector<Part>, const StopToken&) -> expected<Read<Value>, Error>` (run by the job on the pool for the `Merge{request, in_plan_order}` step). `Received<P>` is made only by `Received::make`, which refuses all-Absent slots, so `first()` and `into_first()` always name a parsed slot (P7 review, Ben 3) | NDBC's fallback from last year's file has up to twelve successors. A page that breaks a paging rule ends its chain, so `next` returns an error. A parsed page (USGS: rows, `next` link, extent) is more than its part. |
| A parse that finds nothing is `NoData` | `SlotResult<P> = variant<P, Absent>`: Absent is a parse's success value (a 404 at NDBC is one too); `NoData` is only a fetch's final result. `UnitOutcome = variant<Received{per-slot results}, Absent>`: a unit is Absent only when every slot is; a paired unit keeps the half with data and warns `PartlyAbsent{unit, slot}` | The owner's decision (P6 review): the observed half of a CO-OPS pair is kept when predictions are missing, and the reverse. |
| Plan order: initial order, successors appended | Each unit has a path: initial unit i is `{i}`, the k-th successor of p is `p + {k}`; plan order is the paths' lexicographic order (pre-order) | A unit's successors land right after it, so NDBC's fallbacks keep the precedence order and a window's pages stay in sequence. |
| `Wait{ExchangeId retry_of, delay}`, `WaitElapsed{ExchangeId}` | `TimerId`, from the same counter as `ExchangeId`; `Wait{TimerId, delay}` for retry delays, cool-down holds and the deadline; a timer that fires early (Qt's coarse timers: up to 5 %) waits again for the rest | A timer is not an exchange; one counter keeps every id unique. |
| Ids per machine | `IdCursor`, opaque: `IdCursor::job_start()` for a job's first stage, `Machine::next_ids()` for the next (`Options::ids`) | No id is reused within a job; no raw counter to get wrong. |
| Deadline checked on events | The machine also arms its own deadline timer at start, re-armed if it fires early; `tick(now)` applies the clock alone (`Then` ticks the running stage on an event of the other one). The feed must be monotonic: an event's `now` before one seen is taken as the latest. A start `now` or deadline beyond ±10,000 years fails `ClockOutOfRange`; delays saturate, so `now + delay` and `deadline - now` cannot overflow and no `Wait` is negative | A hung exchange sends no event. UBSan reproduced both overflows. |
| `CoolDown` tells the gate | Every 429, retried or not (Retry-After beyond `max_retry_after`, attempts exhausted), emits a `CoolDown` for the server's wait (or a backoff), at least `min_cool_down` (1 s); the machine also holds its own sends to a cooled origin, and a hold longer than `max_retry_after` fails the unit `RateLimited` | Other jobs must not hammer an origin a failing job saw refuse. The invariant holds in the step stream, where the property tests and the fuzzer check it. |
| `X-RateLimit-Remaining: 0` "is a 429 without Retry-After" | `rate_remaining <= 0` on an accepted response cools the origin for its Retry-After, else the policy's base (at least 1 s), and keeps the response; no retry | The data is good. |
| `Response{status, retry_after, rate_remaining}` | `+ bytes` | `Stats::bytes`. |
| `on(event, now, double unit_random)` | `Jitter` (`make(double)` refuses outside [0, 1), `from_bits(uint64)` is total) | A bad jitter cannot reach backoff. |
| `RetryPolicy` aggregate, `int max_attempts` | Class with `make(Fields) -> expected<…, RetryPolicyError>` (attempts 1–16, 1 ms <= base <= cap <= 1 h, max_retry_after 1 s–1 day) and `defaults()` | A policy with zero attempts or a base above the cap cannot be built. |
| `retry_after` clamped to [1 s, max_retry_after] | Clamped below only; delta-seconds saturate at 2^31 (RFC 9111); all three HTTP-date forms (RFC 9110 §5.6.7), RFC 850's two-digit year read against the Date header's year; `parse_http_date`, `format_imf_fixdate` public | A clamp would hide a long Retry-After; the machine fails with `RateLimited` instead. |
| Attempts per unit | Attempts per exchange slot; `station_or_system`'s one extra attempt counts against `max_attempts` | A paired unit's two exchanges retry independently. |
| `start(request, strictness, retry, deadline, now)` | `start(request, Options{strictness, retry, deadline, priority, ids, max_units, cooling}, now) -> Started{machine, steps}`; `max_units` (10,000) caps the plan (`UnitLimit`) | Designated options; a runaway plan fails instead of growing. |
| Stage bind "in the Job" | `Then<S1, Bind, S2>` (`then.hpp`): one machine with the same event/step protocol; it owns the Cancel latch, the id cursor, the absolute deadline, stage 1's cool-downs and clock, offset progress and the joined trail; stage 1's `Finish` never reaches the job. `usgs::bind(C, rows) -> expected<DataRequest<C>, Failure>` (`DataRequest` made only by bind); `coops::DatumsRequest` | The boundary is where cancellation and ids go wrong; as a pure machine it is property-tested and fuzzed (§6.3). |
| `Fetched{value, warnings, stats}` | `Fetched{value, Trail{warnings, stats}}`, `Trail` a monoid under `+` | A two-stage trail is stage 1's + stage 2's. |
| `Error` alternatives | fetch's prepended to `io::Error`'s (`io::JsonError` joins when H5 adds it), `static_assert`ed distinct; new `WrongCollection`, `Unalignable`, `UnsupportedRange` (NDBC beyond the nameable years), `PagingError{PagingRule, page}`, `DuplicateSeries{id}`, `UnitWithoutExchanges`, `UnitLimit`, `ClockOutOfRange` | Every failure has a value; no failure is punned onto `ParseError`. |
| `UnitMismatch{QuantityId column; Unit first, other}`, `MetaMismatch{QuantityId}` | In io, keyed by `ColumnKey` (the series' quantity identity); the units are optional | A predicted water level is its own quantity (`water_level_prediction`), so a pair is two columns; a part may lack a unit. |
| `Resolution {}`; `NdbcFile{kind, year, optional<month>}` | `Resolution{page}`; `NdbcFile = variant<HistoricalFile, MonthlyFile, LatestMonthFile, RealtimeFile>` | Labels name what exists; no month on a yearly file. |
| `CooledDown{origin, seconds}` | milliseconds | Backoff delays are milliseconds. |
| `struct Column {meta, rows}`; `combine -> expected<Part, Error>` | `io::Part` of `core::TimeSeries`; `combine -> expected<Combined{Part, DropTally}, MergeError>`; `fold` emits one `duplicate_times_dropped` per column (subject the quantity token); an incoming part after the accumulator appends (columns built once) | TimeSeries already holds the invariant. The tally is a monoid, so associativity holds exactly, counts included. Folding 457 parts of 5760 rows went from 5.90 s to 65 ms (Clang 20, Release). |
| `combine` associative | Exactly associative when a column has one unit; with conversions, the plan-order fold (always to the first part's unit) defines the result | Converting c to b and then to a rounds differently from c to a. |
| `merge(parts)` | `merge(request, parts, stop)` (P7 review, Ben 1): a merge that needs the request reads it there, not from a copy in every unit; a long merge stops when the fetch is cancelled (Bryce 4). The CO-OPS datums stage's fold starts from its request's listed entries (identity) and adds each page's table (`with_datums`), so a stage whose every page is Absent keeps stage 1's stations | Each stage's units held a `shared_ptr` to the entries; Absent everywhere was `NoData`. |
| A unit's targets computed by `targets(request, unit)` | Units carry their spelled request (`Composed`), checked when the unit is planned (`initial`, `next`, NDBC's fallbacks); a window or file that cannot be named fails `UnsupportedRange{TimeRange or DayRange}` there; `targets` is total (P7 review, Ben 8) | A target that could not be spelled was a unit without exchanges, found late. |
| — | `FellBack{UnitLabel from, to}` when an absent unit is followed by one with another label (NDBC's sources); lenient `UnitFailed` keeps the unit's io warnings and `Retried`; a lenient chain stopped by a paging rule keeps its page's data with `ChainStopped`; `Abort` names the parses to stop as well as the exchanges | Nothing is dropped silently. |
| NDBC: `realtime2` "when the range ends within 45 days of now" | `Source = variant<Historical, HistoricalLastYear, Monthly, MonthlyDecimal, MonthlyLatest, Realtime>` (October–December's decimal spelling is its own type); ranges start at 1970 (`earliest_year`, NDBC's listing); realtime only when the range began before `now`; `extent(request, source)` for clipping a `{Mon}/{id}.txt` file's rows (`io::clip`) | Its name has no year, so rows of another year must neither reach the merge nor count as duplicates. |
| Throughput "in any 60 s" | `ThroughputCheck`: consecutive windows from the first byte, judged at the progress reports; also the body cap | Progress reports are what the transport sees. |
| `max_pages(window)` | `max_pages(PageBudget{span, cadence, page_rows})`; `PageGuard<Link, Position>` over `PageSummary{rows, optional<Extent>, next}`, `NoPosition` for a site's series; the last position survives a page without one | Generic over io's link type (P3's `Verbatim`); one guard for continuous, daily and resolution pages. |
| Gate in providers | `OriginGate` (`gate.hpp`): a pure state machine (enqueue, release, abort_job, cool_down, tick, set_key, next_wake) for max_in_flight, spacing, cool-downs over queued tickets, withdrawal, round-robin across jobs, interactive ahead of background with background still progressing; P7's Qt gate drives it | Its rules are tested with property tests and fuzzed. |

### 6.11 As built (P7): deviations

P7 built the provider specs in fetch (`mov/fetch/spec/`: `wire.hpp`, `plan.hpp`,
`finish.hpp`, `coops.hpp`, `usgs.hpp`, `ndbc.hpp`, `catalog.hpp`, `github.hpp`), io's
GitHub reader (`mov/io/wire/github.hpp`), and the providers layer: `api_key.hpp`,
`transport.hpp`, `qnam_transport.hpp`, `url.hpp`, `network.hpp`, `data_providers.hpp`,
`catalog.hpp`, `update_check.hpp`, `describe.hpp`, with `detail/job.hpp`,
`detail/result_cache.hpp` and `detail/same_origin.hpp` (implementation, open to the
tests). The tests are the three tiers of §10: the specs through the machine with recorded
bodies (`tests/fetch/test_spec_*.cpp`, pure), the providers over a
`FakeTransport` replaying cassettes (`tests/fixtures/providers/cassettes/`,
`provenance.txt` there), and `QnamTransport` against a local server on loopback
(`tests/providers/`).

| Revision 2 (§6) said | Built | Why |
|---|---|---|
| The provider specs are P7's (§5.7), place open | In fetch, Qt-free: `WireSpec` is `FetchSpec` plus `wire(target) -> WireRequest{Target, method}` (`Get{if_none_match}` or `Post{form}`) and `parse(target, Body{text, content_type, etag}, ctx) -> expected<Read<SlotResult<Parsed>>, Error>`; `OneStage<S>` and `TwoStages<S1, Bind, S2>` name a fetch's machine, events and steps, and `SpecByTarget`/`SpecByMerge` find the spec that answers a `Parse<T>` or a `Merge<Request, Part>` | The rules that go wrong (paging, the echo rule, clipping, the folds) are tested in virtual time under fetch's 90 % gate, and the CLI runs the same specs. A target carries what its parse needs (USGS: the epoch; NDBC: the extent), because stage 2's request lives inside `Then`, out of the job's reach. |
| `Transport::start(const fetch::Send&, const RequestHeaders&, receiver, Done)` | `start(HttpRequest{url, origin, user_agent, optional<ApiKey>, optional<EntityTag> if_none_match}, receiver, Done)`, `Done` taking `Completion = variant<Answered{Response, body, content_type, optional<EntityTag>}, TransportErrc>`; `Exchange` owns an `ExchangeControl`. The key is revealed into its header by the transport only. An ETag is `EntityTag` (1-1024 visible ASCII bytes) from the body onward | The Network builds the request, so a transport sees only HTTP. A failure has no body, and a malformed ETag cannot travel back into If-None-Match (P7 review, Ben 4, 7). |
| The key "for Origin::usgs" | Attached when the URL's origin (`io::wire::origin_of(wire.target)`) is USGS, with a `Q_ASSERT` that the spec's origin agrees; a fetch test checks `S::origin(t) == origin_of(S::wire(t).target)` for every spec (Nate S3) | The URL is what goes on the wire. |
| Redirects "only https with the request's own host and port" | The request's own scheme, host and port | Every request is https (`base()`, `Verbatim`), so it is the same rule; stated this way it is testable over loopback http, where the fourth same-origin redirect, another port and another scheme are each refused. |
| Body cap: the transport counts decompressed bytes | `fetch::ThroughputCheck` judges the bytes read at every `readyRead` and at the final `readAll` in `on_finished` (Nate N1) (body cap and `too_slow`); a network-level error (Qt's 1-199) wins over a status already received; Qt's `UnknownContentError` (299) with `Content-Encoding` is `body_too_large` only on a body the machine reads (a 2xx; a CO-OPS 400 since decision 40): Qt also reports statuses it has no error for (429 among them) as 299, and those are responses (Nate B1: a gzipped 429 is `Response{429, Retry-After}`). An ordinary-ratio gzip body (about 3:1, under Qt's bomb check) past the cap is refused by our count | A timeout or a dropped connection after the headers cuts the body: it is not a response. |
| Abort | `QnamExchange::abort` cuts the handlers and deletes the reply at once; only `on_finished` (inside the reply's signal) defers the delete. A completion already posted when an abort lands is dropped at delivery | Nothing of an aborted exchange waits for the event loop (Bryce 7; the destroy-mid-flight test runs under asan-qt). |
| The gate is released when a completion arrives | After the machine has seen the completion | A 429's `CoolDown` reaches the gate before the next exchange to that origin is admitted (the tests' two jobs on NDBC). |
| `OriginGate` keyed by `KeyPresence` | `set_usgs_key` calls `OriginGate::set_key`: queues, tickets in flight and cool-downs stay, and the new limits apply at once | Rebuilding the gate when idle could wait forever and dropped pending cool-downs (P7 review). |
| The Network's clock | `now()` is the system clock (or `clock_start`) at construction plus the steady clock's elapsed time, and what a sleep of the computer took from that (§6.1); the gate and the machines see only it. `FetchOptions::timeout` (milliseconds) becomes the machine's deadline at the fetch's start | A wall clock that is set back cannot stretch a cool-down (Bryce 2). |
| `fetch(Request, Priority)` | `fetch(Request, FetchOptions{priority, strictness, timeout, retry})`; `NetworkOptions::clock_start`; `RetryPolicy::single_attempt()` (named, `static_assert`ed against `make`) | The CLI needs `--partial` and `--timeout` (P9b); the update check makes one attempt. A fixed clock start makes NDBC's plans (which depend on `now`) replayable. |
| `CoopsResult = variant<TimeSeries, ObsVsPred, WindSeries>` | `fetch::coops::Result = variant<TimeSeries, ObsVsPred, PartialPair{present, PairHalf missing}, WindSeries>`, mirroring `core::coops::shape()`; a pair whose one half had no data in any window is a `PartialPair` (with `PartlyAbsent` per window) | Core has no wind type; an `ObsVsPred` cannot hold a missing half, and a bare `TimeSeries` would hide that it is half of a pair (Ben 2). |
| `NdbcProvider::Value` a one-station `StationTable` | `AtStation<StationId<Ndbc>, io::Part>`, keyed by quantity. `UsgsProvider::series` gives a `core::usgs::SeriesSet` (a repeated id fails `DuplicateSeries`); `DataSpecOf<C>` maps a USGS request to its stage-2 spec, with no default | A `StationTable` needs the station's name and position, which the request does not carry; the app joins the catalog entry. |
| Result cache | Type-erased LRU, linear lookup (at most 64 entries), 1 KiB + 24 B per sample; a daily request's end taken as its last day + 12 h (UTC-12 is the westernmost offset in use). An entry is `Cached{shared_ptr<const Value>, Trail}`: the job's merge task copies the final value on the pool, the Network's thread inserts the pointer at `Finish`. A result whose trail has `UnitFailed` or `ChainStopped` is not cached; a hit's trail has no stats, `Retried` or `CooledDown`. A hit is a pool task that copies and projects the value, so each consumer owns its own | Requests are regular but not ordered or hashed; 64 entries make a scan cheap. The Network's thread does only O(1) work per hit or insert (Bryce 3; timings below). |
| Job | `detail/job.hpp` (detail, so the tests run toy plans through it): `Job<Plan, Out>` with a projection (a move into the provider's value) and an optional cache store. A parse or merge that throws `bad_alloc` is `OutOfMemory`, anything else `TaskFailed`; the merge has a stop flag like the parses; an `Abort` withdraws every named queued ticket before it releases the in-flight ones, and `admitted()` for an id the job no longer holds gives the place back, so a cancelled fetch starts nothing more; a body the machine did not parse is dropped after its event; a `Parse` without its body fails the unit instead of hanging; `~Network` moves its jobs out before shutting them down. Jobs are owned by the Network and deleted later when they finish | A task that ended without a result would leave the machine waiting forever. |
| Catalogs | `CatalogBuilder::fetch<P>()` (lenient, background) builds `io::Catalog<P>` with the header's `generated` the build's start and the lists' URLs as sources. CO-OPS: `Then<CoopsListsSpec, CoopsBind, CoopsDatumsSpec>`; every datums unit holds the listed entries (`shared_ptr<const>`), so a station whose `datums.json` failed is kept without a table. USGS: the rows grouped into sites (a site that repeats a series id is left out, `station_skipped` `duplicate_series`; since P10 a series with neither a first nor a last date is left out, `series_skipped` `no_period`, and a site left without series, `station_skipped` `no_series`: decision 45). NDBC: every listed station but the DART-only ones (`dart="y"` and every other feed `"n"`; `station_skipped` `dart_only`; decision 39). Each build's request carries its `CatalogHeader`, and its merge makes the `io::Catalog<P>`. `CatalogStore{load<P>, refresh<P>, cache_path<P>}`: `load` reads the snapshot resource and the cache off the GUI thread and applies `choose_catalog`; `refresh` refuses a build whose trail has `UnitFailed` or `ChainStopped` (`Incomplete{failed_units}`, Nate S2) and a CO-OPS build with fewer than half the current datum tables (`TooFewDatumTables`), applies `accept_refresh`, and writes the cache on the pool. `Refreshed{expected<Catalog, RefreshProblem>, optional<io::Error> write_error, Trail}`: a failed write leaves the accepted catalog in use for the session and reports the error | A lenient build is not the provider's whole list; a catalog that cannot be written is still newer than the one in use. |
| Snapshots | `data/stations/{noaa_coops,usgs,ndbc}.json` compiled in as `:/mov/stations/<provider>.json`; placeholders (no stations, generated 2026-01-01) until P10, which gzipped them (`.json.gz`, decision 44; §7.1). The package presets set `MOV_REQUIRE_STATION_SNAPSHOTS`, which registers the ctest `station_snapshots_not_empty` (since P10 `tests/io/check_station_snapshots.cpp`, with a `_rejects_placeholders` twin): a package build fails its tests until real snapshots are committed (Nate N7) | The loading and refresh path is P7's, the content P10's; a placeholder must not ship. |
| Update check | `UpdateCheck::fetch(ReleaseRequest{optional<EntityTag>})`, background, `single_attempt()`; `classify_update(result, current)` gives `UpdateAvailable`, `NoNewerRelease`, `NotModified` (304: the app keeps the outcome it stored with that ETag) or `CheckSkipped`. Its unit label is `LatestRelease`. The body reader is io's `wire::github::parse_latest_release` (tested, fuzzed: `fuzz_github_release`); an `html_url` outside `https://github.com/zcobell/MetOceanViewer/releases/` is `bad_member` (Nate S5; a fuzz law) | A skipped check is not an error to show (§6.8); the release page is a link the app opens. |
| `describe()` in providers | In fetch since the Phase 3 fix round (§6.9); io's enumerators have phrase tables checked against their order, fetch's are exhaustive switches | Both edges link fetch; the CLI must not need Qt to describe an error. |
| Qt keywords | `QT_NO_KEYWORDS` is a Qt-layer policy (`mov_enforce_layer` in `cmake/Layering.cmake`: public on every library of a Qt layer, private on its executables); fetch no longer names anything `slots` (`Received::slot_results`) | No identifier of ours depends on Qt's macros being off; the Qt layers spell `Q_SIGNALS`, `Q_SLOTS`, `Q_EMIT`. |
| `drive(QFuture, timeout)` asserts no job is alive | `drive` returns `expected<T, DriveError{timed_out, canceled}>` and runs the deferred deletions; the providers' tests check `Network::live_jobs() == 0` after it (`finish()`) | `tests/support` does not link providers. |
| `tests/support/local_http_server` | `tests/providers/local_http_server` | Only the providers' tests use it. |
| Cassettes recorded with `--record-cassette` | Recorded for P7 from the live APIs with `tools/record_cassette.py` (keyless; it refuses a URL naming a key; procedure in `provenance.txt`); a cassette's body is a path under `tests/fixtures/` (the io recordings are reused). The hygiene test scans every cassette for a key name ignoring case (Nate N5) | The CLI's recorder is P9b's. |
| fetch's `ndbc::month_token` dropped for io's | Kept at P7; dropped in the Phase 3 fix round (nothing called it) | Removing P6's public function was not P7's to do. |
| §10.6: providers 85 % | coverage-qt gates `src/providers` at the overall 80 % on its own (87.8 % at P7; fetch 96.3 %); the CI coverage job runs coverage-qt | The Qt-free layers' surplus cannot carry it; the target stays 85 %. |
| Sanitizers on the Qt layers | The `asan-qt` preset (asan plus the Qt layers; its tests the labels `qt`, offscreen, and since Phase 5 `gui`, under Xvfb) and the CI job `sanitizers-qt` (Nate S4) | B23, the destroy-mid-exchange test and the job's pool tasks are lifetime claims; ASan checks them. |
| `Body` is an accepted (2xx) exchange's | `Body` also carries the HTTP `status` (`success()` for 2xx), which the job and the spec driver fill from the response; the CO-OPS parses (`DataSpec`, `CoopsListsSpec`, `CoopsDatumsSpec`) read a non-2xx body only through `coops::refusal_of(api, body)` (`io::wire::coops::read_refusal`, else `HttpError` with the status). The machine keeps the status of a `refusal` exchange in its `Parsing` slot and fails anything from that parse but a service refusal (`is_service_refusal`), `TaskFailed` or `Cancelled` as `HttpError` (decision 40, 2026-12-12). The Qt transport counts every status's body against the cap; Qt's decompression refusal (299) is `body_too_large` for a body the machine reads (`fetch::reads_body(classify(origin, status))`: a 2xx or a CO-OPS 400), so a bomb at a CO-OPS 400 is refused as at 200 and one at a USGS 400 stays a response (tested, with a gzipped 400 refusal that arrives whole) | CO-OPS sends its refusals with 400 since 2026-12 (§1.1); a refusal decides as designed in §4.3, and nothing is classified that the service did not say. |
| N6 (drop NDBC stations whose every feed is `"n"`) | Not done | On the live list of 2026-10-16 14:55Z (1306 stations), 342 stations list every feed `"n"`, among them 41002 and 42040, which serve standard met: the flags do not say what a station serves. Only DART-only stations are hidden (decision 39). |

### 10.7 As built (P8): deviations

P8 recorded the fixtures that were still missing, measured the compression ratios and
gzip member counts (§1.1–§1.3), checked the NDBC month codes, and built the live tier
of §10.5 and its workflow. Recorded on 2026-12-13 (provenance in
`tests/fixtures/io/ndbc/provenance.txt` and `tests/fixtures/providers/cassettes/provenance.txt`):

- `tests/fixtures/io/ndbc/41002a2026.txt.gz`, October 2026 under its letter code, byte
  for byte (an io golden, a `fuzz_ndbc_stdmet` seed `october_gz`).
- Cassettes `ndbc_october_letter` (a finalized October fetched by its letter, one
  exchange), `ndbc_historical_gzip` (a year's `.txt.gz`, served without
  `Content-Encoding`, inflated by the parse) and `coops_refusal_400` (a refusal with
  HTTP 400); their bodies are the io fixtures.

| §10.5 / §12 says | Built | Why |
|---|---|---|
| "One small request per provider asserting structure only" | Two live executables besides the plumbing test (`mov_live_tests`). `mov_providers_live_tests` (`tests/providers/test_live_wire.cpp`): the CO-OPS error envelope, a metadata station list and datums table, a USGS chain of three pages that continues by `cursor` (resolution, then `limit=2`; the third page's link is the offset echo or none), both USGS refusal shapes (OGC 400, api.data.gov 403 for a made-up key), and `activestations.xml` through the subset scanner; and `test_live_providers.cpp`: one fetch per provider (CO-OPS, USGS, NDBC, the update check) through a `Network` over the real `QnamTransport`. `mov_io_ndbc_live_tests`: the id case per directory, header tokens, and the month codes. About 35 requests a night | A body read by io's readers fails on a changed shape with the reader's error. The end-to-end fetches run the transport the cassettes replace (redirect policy, `Content-Encoding`, limits). |
| "Each check retries once" | Wire checks: `live::get` retries a transient failure (the statuses `fetch::classify` retries or cools down for, and the transport failures below) once after 5 s. End to end: the `Network`'s own retry policy, inside a 150 s `FetchOptions::timeout`, so a slow night ends as `DeadlineExceeded` (a skip); the drive's 180 s bound is a backstop whose expiry fails as a bug | The providers already retry; a second layer would only stretch a bad night. Without a deadline the Network's backoff and `Retry-After` outlast any drive bound, and a slow origin would fail as a change. |
| "An unreachable origin (DNS, connect, 5xx after the retry) is a SKIP" | Also a timeout, a dropped connection, a 429, a CO-OPS gateway refusal, a fetch deadline, and GitHub's 403 (its keyless limit, 60 an hour, shared by a runner's address). A TLS failure, a refused redirect and the body cap fail. The workflow lists every skipped check in the run's summary and in the issue | Those would recur on every retry: they are changes, not outages. A skip is green, so a check that skips every night (a hostname retired for good) must be visible somewhere. |
| One NDBC station | Each NDBC check asks several stations (buoys 41002, 44013, 46042; C-MAN KATP, CWCI) and passes on the first that serves; the end-to-end fetch moves to the next buoy on `NoData`. Last year's October to December are probed only once finalized (two months after each ends) | 41002 stopped reporting on 2026-10-03 (its October file ends there, `realtime2/41002.txt` is 404): a silent buoy is neither an outage of the origin nor a changed shape. |
| NDBC: "month codes 10–12 try `a`/`b`/`c` and then decimal until §1.3 is verified" (§5.2) | October's `a` verified, its decimal spelling 404; the plan still tries the decimal spelling after a missing letter for all three months | November and December were not finalized on 2026-12-13. The rule lifts when all three are verified (the live probe checks each once finalized); until then an unfinalized late month costs one extra 404. |
| `live-api.yml`: nightly, `continue-on-error`, `ctest -L live`, one deduplicated issue | As designed, on `dev-qt`, building only the new `live_api_tests` target (every `mov_add_test(… LIVE …)` executable, collected in `tests/CMakeLists.txt`). The issue (label `live-api`, created if missing; title "Live-API check failed") is opened, or commented on, after any failed step, with the run's link and `LastTestsFailed.log`. The secret `USGS_API_KEY` reaches the tests as `MOV_USGS_API_KEY` (the CLI's variable, §8), and `live::get` refuses a key for any origin but USGS. The issue step also runs when the job is cancelled (its timeout). Only by hand: the nightly schedule was taken out on 2026-12-29 (release-plan.md §3). Not yet run on GitHub (CI is off); checked locally with actionlint 1.7.12 and shellcheck | A build failure also needs a look; one issue per failure streak keeps the noise down. |
| CO-OPS refusals "are HTTP 200" (§4.3) | They are HTTP 400 now (§1.1). The live wire check accepts either status and reads the envelope (`read_refusal` for a 400); the end-to-end check fetches a datum the station lacks and expects `datum_unavailable`; the cassette `coops_refusal_400` pins the classified `ServiceError` | Decision 40 (Q6, §13.2): a CO-OPS 400 is read for its refusal. |
| "Missing fixtures" (PA §1.9, §2.6, §3.5, §6) | P2–P4 recorded most of them. Not recorded: `high_low`, `daily_mean`, `f=csv` pages and GitHub's `/releases` list (v5 does not ask for them); a USGS 429 (only by exceeding the rate limit); PA's "tidal site" USGS-02492000 (it is Bogue Chitto River near Bush, LA, a stream site) | Nothing v5 reads is left unrecorded. |

Review (neckbeard-nate, jason-turner) changed the live tier as the rows above describe:
fetch deadlines, the shared `classify` table, the key restricted to USGS, several
stations per NDBC check, the January guard, skips listed in the run's summary, the
issue step on cancellation, `add_dependencies` for `live_api_tests`, and compile-time
`ParameterCode`/`FetchOptions` constants with `static_assert`s on the skip/fail rule.
Not done: one ctest test per case (`DISCOVER`) for the live executables (the per-case
lines in the `-V` log and the summary serve), and a providers-only Qt switch without the
MapLibre `gui` feature for the live job (an owner question: the job shares the
`linux-gcc-gui` vcpkg cache, restore-only, like `sanitizers-qt`).

### 9.5 As built (P9a): deviations

P9a built the skeleton and the commands that need no network: `convert` and `hwm-stats`.
`docs/cli.md` documents both.

| Revision 2 | As built | Why |
|---|---|---|
| `main()` builds `QCoreApplication` and `exec()`s once; `run` parses with `QCommandLineParser` into `ParsedArgs`, then `to_command(ParsedArgs)` | `to_command(span<string_view>)` scans argv itself (subcommands, `--name value` and `--name=value`, `-o`, `-h`, `--`, one occurrence per option). `mov_cli` and `metocean-data` are Qt-free and build in every preset. `main()` hands `run` the terminal and the clock. | `QCommandLineParser` has no subcommands, and with it the parser could only be tested in the Qt presets. The offline commands have no event loop to run. P9b adds the Qt edge for `fetch` and `stations`: `QCoreApplication`, one `exec()`, and the providers in `Services`. |
| SIGINT: flag plus a self-pipe byte (POSIX), a queued call (Windows); exit 130 because the flag is set | The handler counts the signal in a lock-free atomic; the second ends the process with `_Exit(130)` (Windows: `SetConsoleCtrlHandler`, the second Ctrl-C `TerminateProcess(130)`). A SIGINT ignored at start (a background job) stays ignored. There is no self-pipe yet: the commands poll the flag through io's `StopToken`. The commit of a file output is the decision point: a run that committed before the flag took effect exits 0, so 130 always means the target is untouched. | There is no event loop to wake in P9a; P9b adds the wake-up (a self-pipe watched by a `QSocketNotifier`, or a queued call). After the commit, 130 would claim an untouched target that is not. |
| `convert IN -o OUT [--format] [--crs] [--stations] [--cold-start]` | Adds `--station-file`, `--kind` (ADCIRC), `--variable` and `--layer` (D-Flow FM). `--crs` is required for model output. Each option applies to some input kinds; given for any other kind, or missing where required, it is a usage error after detection (exit 2). | The ADCIRC ASCII and D-Flow readers need these values, and the readers take no default CRS (CD §5). Ignoring an option silently would hide a mistake. |
| `hwm-stats FILE [--units ft\|m] ...` | `--units` is required. The text report keeps v4's lines and adds the mean error and the error classes. `--format json` writes `metoceanviewer-hwm-stats` 1.0 (`docs/cli.md` §2). No wet mark is exit 3; the other `HwmStatsError`s are exit 1. | The file does not say its unit, and a silent default would mislabel the report (the `--datum` argument of §9.1). |
| CSV, JSON and IMEDS stream into the output | `convert` writes files through io's writers, which take a `core::StopToken` (the interrupt flag): checked between the 64 KiB chunks of the text writers, between the data variables of the station netCDF writer, and right before every rename (`write_file_atomic`, `write_netcdf_atomic_impl`). A stop is `Cancelled` with the target as it was. Standard output is still formatted whole (it is written only on success). Measured (release, 2,000,000 samples, 58 MB of IMEDS in): peak RSS CSV 190 → 109 MiB, JSON 175 → 109 MiB, IMEDS 150 → 109 MiB, netCDF 109 → 109 MiB; what remains is the input table. A netCDF file is now built in memory before its bytes are written (CD §4.4), which adds about three times the file's size at the peak. | The streaming the design asked for, and an interrupt honored mid-write. |
| EPIPE: SIGPIPE ignored, a write that fails with EPIPE ends quietly | Also on Windows: a failed `_write` whose `_doserrno` is `ERROR_NO_DATA` or `ERROR_BROKEN_PIPE` is EPIPE. A write that makes no progress is EIO. | The CRT does not map a closed pipe to EPIPE everywhere. |
| `-o FILE` | An existing target that is not a regular file (directory, FIFO, device) is a usage error, a symbolic link is followed and stays; `-` as an input is refused. | The atomic write could not write a FIFO; standard input is not an input format. |
| `describe()` per error type | One place, `src/cli/describe.cpp` (since the Phase 3 fix round the sentences are fetch's, `mov/fetch/describe.hpp`, and the CLI keeps the tokens): the variants are visited, and each enum has a table checked against its enumerator order at compile time. A netCDF-C status prints as netCDF-C's text (`io::nc::status_text`, `nc_strerror`) and its number. | Keeps lizard's complexity bound; the CLI may not include `<netcdf.h>`. |
| `convert` input | Daily station netCDF files (SN 16) are read with `read_daily_station_netcdf` and written as daily station netCDF, daily CSV or series JSON; IMEDS output of daily input is a usage error (`io::accepts_daily`), before the data is read. | Decision 34. |

### 9.6 As built (P9b): deviations

P9b built `fetch` and `stations` and the Qt edge of the CLI (`src/cli/qt/`, the
`mov_cli_qt` library, built with the Qt layers). `docs/cli.md` §3 and §4 document both.

| Revision 2 | As built | Why |
|---|---|---|
| `main()` builds `QCoreApplication`, calls `run`, `exec()`s once | With the Qt layers `main()` makes the `QCoreApplication` (the app's names, so the catalog cache is the app's; `LC_NUMERIC` reset to `C`), a `NetworkRunner` and an `InterruptWake`, and queues `cli::start(args, services, on_exit)` with `QTimer::singleShot(0)`; `on_exit` calls `QCoreApplication::exit(code)`. `run()` stays for builds without Qt and for tests; `start()` hands `fetch` and `stations` to `Services::start_network`, and without one they are the usage error `needs_network`. | One parser and one outcome path for every command; the offline commands still build and run Qt-free. |
| SIGINT wakes the loop: self-pipe (POSIX), queued call (Windows); `whenAll` over the cancelled futures | `terminal::open_interrupt_pipe()` (non-blocking, close-on-exec) and a `QSocketNotifier`; on Windows the console handler sets an auto-reset event (`terminal::open_interrupt_event()`, made once and never closed), which a `QWinEventNotifier` on the main thread watches: the handler's thread touches no Qt object (not yet built: the MSVC cross-check has no Qt). The runner `cancelChain()`s every pending station future and ends the run at once with 130, unless the output is being written: the writer stops on the flag (`Cancelled`, target untouched) or commits first (then the run's own code). Interrupted or failed is decided by the flag, not by whether the runner heard of the interrupt yet. It does not wait on `whenAll`: the cancelled jobs are destroyed with the `Network` after `exec()` returns. | `cancelChain` reaches the jobs (§6.4); waiting for them to finish adds nothing a destroyed `Network` does not do. |
| `stations build --out FILE` | `-o FILE\|-`, as every other output (decision 41). A build whose trail holds `UnitFailed` or `ChainStopped` fails (exit 1, nothing written) unless `--partial` (exit 4). `stations list [SELECTION] --format text\|csv\|json` (JSON is a catalog of those stations) and `stations show --station ID` (text: what the station offers). | One output spelling. A snapshot that silently lost a station list would be committed. |
| `--units metric\|english` | Built after P9b (decision 42). Without it every series keeps the provider's unit (D13), and a later station whose unit differs from the first station's is converted to it (`assemble`). With it, once every station is done, one task on the writer queue converts each station's series with `in_system` (polling the flag between stations), decides the outcome, then assembles and writes; the main thread only reports what it returns. The conversion uses `core::convert(series, UnitSystem)` (`docs/core-design.md` §2.14): metric is the registry's canonical units, English CO-OPS's `units=english` and ft³/s; conductivity and units of no family stay. A series without a unit, in a unit of another family, or a daily statistic the map does not fit (`core::statistic_scale`: an offset for a sum or standard deviation, anything but the identity for an unknown code) is `unit_not_converted`, one diagnostic per series. Without `--partial` they are errors and the run fails (exit 1, nothing written); with `--partial` they are warnings and the station counts as failed, so it is left out (exit 4 when another station has data, 1 when none has). The IMEDS refusal of daily values and the netCDF refusal of English both check a dry run's `-o` too. `--units english` into station netCDF is a usage error (exit 2): the format stores the canonical units (`docs/station-netcdf.md` §6). `--dry-run` checks the option and is otherwise unaffected. | Which English unit each family takes was the owner's decision; a conversion that cannot be made is an error, not a pass-through. |
| `--progress` | Deferred to Phase 4 (decision 43). | It will share the GUI's progress model; warnings and errors already name each station. |
| Selections: `offered` decides for `--station` | For CO-OPS and NDBC as designed. USGS: the catalog holds only the map's series (decision 33), so it decides only for a continuous request by parameter 00060, 00065, 62620 or 62619; for other parameters, a series by id or daily values the station need only be in the catalog, and the site's series resolution decides at fetch time (no such series is no data). A named station must be in the catalog for every provider. | A refusal by a catalog that does not list the series would be wrong. |
| `--partial`: per-station outcomes | With `--partial` a station that failed entirely is a warning and counts as `ok_partial` when another station has data, so the output holds the others (exit 4); when none has data the run fails (exit 1). | §9.2 says the output holds what succeeded; under the §9.3 table a failed station would make exit 1 and commit nothing. |
| Memory estimate: "window length over the product's cadence" | CO-OPS by the product's interval (a pair counts two columns, wind three, though the output keeps one); USGS instantaneous one a minute, daily one a day; NDBC one row every 10 minutes of 14 columns; per station times stations, saturating. | An upper bound from the request alone, before any network. |
| `--dry-run`: the planned URLs | Each station's first requests (`S::initial`, `S::targets`): USGS shows its stage 1 (the series lookup) only, and NDBC its first source, not the fallbacks. A request that will carry the key is noted `X-Api-Key: (redacted)`. The catalog is still read and the selection checked. | The later requests depend on the answers. |
| `--timeout SECONDS` | Each station's fetch (`FetchOptions::timeout`); `stations build`: the build. | The machine's deadline is per fetch (P9). |
| `--record-cassette DIR` (hidden) | `RecordingTransport` wraps the run's transport and keeps every answered exchange. When the run ends the recording is closed (later completions are not kept) and a copy is saved on the writer queue: `DIR/bodyN.json\|txt`, then `DIR/exchanges.json`, then an earlier recording's `bodyN` files the new one does not have are removed; the flag is checked before each file, bodies named `providers/cassettes/<DIR's name>/bodyN.ext`. Nothing is saved after an interrupt, a usage error, or a run without exchanges; with `--dry-run` it is a usage error. A key (`--api-key-file`, or `MOV_USGS_API_KEY` for a USGS command) is a usage error before anything starts; a request that carries a key, whose URL names one, or that is not https is refused unsent (`TransportErrc::other`, not retried) and nothing is saved; the saved text is checked for `api[-_]?key` as `tools/record_cassette.py` does. | The cassettes must never hold a key (§8). |
| Sessions | Each command runs in a `Session` (a QObject, the context of its own continuations: destroying it drops them; a fetch session cancels its fetches when destroyed). `launch_more` enters a station in `pending_` before attaching its continuation and does not re-enter itself: a fetch that ends inside `begin()` (UnitLimit, ClockOutOfRange, a range the spec refuses) runs its continuation during `then()`, and completion is decided once, after the loop. An interrupt that arrived before `start()` ends the run with 130 before anything is made. | Review (neckbeard-nate). |
| Writes | Outputs and cassettes are written on a `SerialQueue` the runner owns (netCDF-C is not thread-safe; a one-thread `QThreadPool` before GP); stations files and the key file are read on the main thread before anything starts; `--catalog` is read on the global pool. | |
| `metocean-data` exit codes and messages | Fetch errors render with `fetch::describe` and the code `fetch.<alternative>` (a visit, so a new alternative must get a token); warnings `fetch.<warning>` or io's `warning.<code>`; each message starts `station <id>:`. | |

### 7.1 As built (P10): the committed snapshots

The snapshots are gzipped catalog files, `data/stations/{noaa_coops,usgs,ndbc}.json.gz`
(decision 44), compiled in as `:/mov/stations/<provider>.json.gz` and read by
`io::parse_station_snapshot`: one gzip member inflated under `io::max_snapshot_bytes`
(16 MiB), then the catalog reader without C9's clock check. The plain catalogs are not
in the history.

Built 2026-12-13 between 17:34 and 17:36 UTC from the live, keyless APIs (`metocean-data`
5.0.0, the dev-qt preset, on d8e6c991 plus this work package):
`tools/update_station_snapshot.sh build/dev-qt/src/cli/metocean-data coops usgs ndbc`,
run in the dev container. Each file's `generated` and `sources` record its build. No USGS
key was used: the catalog is one request (one page), and USGS did not rate-limit it.

| Snapshot | Stations | Bytes: plain, gzipped | Build warnings | Against the live lists |
|---|---|---|---|---|
| `noaa_coops.json.gz` | 378 (247 with a datum table; predictions: 240 `any_interval`, 4 `hilo_only`) | 122,846, 18,072 | `station_skipped` `id` ×379 (the prediction list's ids that are not station ids), `no_active_sensor` ×8; `datum_unknown` for HWI, LWI and PRVD02 | waterlevels 303 ∪ met 315 ∪ airgap 21 = 386 ids; the 8 left out are the `no_active_sensor` ones |
| `usgs.json.gz` | 16,902 sites, 27,925 series (00060 14,318; 00065 13,432; 62620 144; 62619 31; all statistic 00011) | 7,231,831, 1,250,050 | `series_skipped` `position` ×16 (rows without geometry), `no_period` ×1,139 (decision 45); `station_skipped` `no_series` ×554 | 29,080 rows listed, 17,456 sites with a position; October's measurement was 29,017 rows of 17,438 sites (§1.2). 27,649 series are Primary; 79 sites have no Primary series; 7,588 series ended before 2026-11 and stay (D33); 11 sites belong to other agencies (`VA087-` 6, `TX071-` 3, `USCE-`, `USFS-`) |
| `ndbc.json.gz` | 1,317 | 242,347, 38,601 | `station_skipped` `dart_only` ×40 | 1,357 listed − 40 DART-only (D39). 41002 and 42040 are present, as are the 394 stations whose every feed is `"n"`, 36 of them DART platforms with `dart="n"` (D39 keeps them). 36 four-character and 18 seven-digit ids (D38) |

**Rebuilt in GC (2026-12-16 08:33–08:38 UTC):** the CO-OPS snapshot only, with
`tools/update_station_snapshot.sh build/dev-qt/src/cli/metocean-data coops` (Debug build,
dev container, keyless). 1,398 stations, 1,020 more than P10's 378 and none removed:
1,023 of the tide-prediction type (`docs/gui-design.md` §5.2), the 1,020 harmonic
stations of the prediction list that are in no other list and 3 gauges whose sensors are
all inactive; 1,265 with a datum table (2 prediction-only stations have none, 8764311 and 9450623,
and so serve predictions at MSL only: `core::serves`); predictions
1,260 `any_interval`, 4 `hilo_only`. 407,228 bytes plain, 63,150 gzipped (rebuilt again
after GC's review, the same stations: the tide-prediction list's float-precision positions
are now the float's shortest text, 29.8127 rather than 29.812700). Build warnings:
`station_skipped` `id` ×379, `subordinate_only` ×1,859 (2,242 type S less the 379 TEC ids
and the 4 gauges), `no_active_sensor` ×7; `datum_unknown` for HWI, LWI and PRVD02. The
build took 4 min 43 s (the second 4 min 48 s): 1,402 requests (4 lists, 1,398 `datums.json`) at the CO-OPS
host's 200 ms spacing (`fetch::policy`, at most 5 starts a second) need at least 280 s,
so the spacing, not the network, sets the time. That is the snapshot build's full sweep.
The app's refresh carries the tables forward (decision 89, §6.7): 332 to 366 requests,
66 to 73 s (estimated from the request count and the spacing, not measured live), against
P10's 382 requests and 76 s.

Checks: ids unique and sorted in each file; every latitude and longitude in range, none at
(0, 0); no USGS series without a period of record and no site without series. Two builds
minutes apart (before decision 45) differed only in `generated`, the sources' `retrieved`
and two USGS series' `last` day (upstream data that moved), so the catalog text is
deterministic (C3); `gzip -n -9` writes no name or time, and recompressing a snapshot's
content with GNU gzip gives the same bytes. The package gate (`station_snapshots_not_empty`,
`tests/io/check_station_snapshots.cpp`) reads each snapshot as the program does.
Measured in the dev-qt (Debug) build before the snapshots were gzipped,
`metocean-data stations show --provider usgs` took 4.8 s and peaked at 112 MB RSS (NDBC:
0.21 s, 23 MB); off the GUI thread in the app. A release-build measurement is still to do.

| Review (P10, neckbeard-nate) | As built |
|---|---|
| The snapshot was read with C9's clock check: a clock more than a day behind the build gave no catalog at all | `io::parse_station_snapshot` reads without a clock (the check is skipped, not given a far-off time, whose arithmetic overflowed for a `generated` before 1970: follow-up review); the cache keeps the check. Tested in io (a snapshot generated 1969-12-31) and in providers with a clock at 2020-01-01. |
| Two refresh tests refreshed the compiled-in snapshot and one CLI test expected it empty | The refresh tests start from the recorded list's catalog; one test checks the snapshots' invariants only (not empty, 41002, 8729840). |
| The update script checked only that a build is not empty | It refuses a build under half the snapshot's stations unless `--force`, and prints old → new counts, ids added and removed, and sizes. |
| The hooks rejected the snapshots (size, codespell on place names) | Decision 44: gzipped; `data/stations/` is recorded data for codespell and the whitespace fixers, and has a 2 MB cap of its own (1000 KB elsewhere). |
| 554 sites (1,139 series) had no period of record | Decision 45: such series are left out, and the sites with them. |

| §7 / §6.11 says | As built | Why |
|---|---|---|
| NDBC: `met="y"`, 905 of 1,354 | Every listed station but the DART-only ones | Decision 39 superseded the table's filter (§6.11, N6). |
| USGS: "measured in P3" | 16,902 sites, 7,231,831 bytes of catalog (1,250,050 gzipped) | The table's count was open. |
| Placeholders until P10 | Real snapshots, gzipped | The package presets' gate (`MOV_REQUIRE_STATION_SNAPSHOTS`) now passes. |

### 6.12 As built (GP): provider changes for the app

GP (`docs/gui-design.md` §9) built `SerialQueue`, made rule 2 a type (`Head`, `keep`,
`KeptChain` in `chain.hpp`, replacing the CLI's `cancel_unfinished`), moved
`run_guarded` from the CLI into providers (`guarded.hpp`, `serial_queue.hpp`; the
Qt-free `guarded` and `Thrown` into `mov/fetch/thrown.hpp`), made cache hits finish on
the `Network`'s thread, split `CatalogStore::refresh` into a `RefreshStop` and its
settled outcome, moved the providers'
test support to `tests/support/providers/`, and found the root cause of the 6.11.3
`cancelChain()` hang (§6.4). The CLI runs on all of it with its goldens unchanged.

| The design said | Built | Why |
|---|---|---|
| `cancel_unfinished`: cancel when `isValid()` and not `isFinished()` (the CLI's, §6.4) | `KeptChain::cancel()`: cancel when not `isFinished()` | `QFuture::isValid()` is false for a continuation that has not started, so the CLI never cancelled a pending fetch: an interrupt or a strict failure left the other stations' exchanges running until the runner's `Network` went. Regression tests: `test_chain.cpp` (the head is cancelled) and the CLI's interrupt case (no exchange open once the run has ended, before the runner goes). |
| `run_guarded` "turns a throw into a value" | `fetch::guarded(task, on_throw)` (Qt-free, `mov/fetch/thrown.hpp`) calls `on_throw(Thrown)` (`out_of_memory` for `std::bad_alloc`, else `other`); `on_throw` must be noexcept and return the task's type. `fetch::error_of(Thrown)` gives `OutOfMemory` or `TaskFailed`, `thrown_of(const Error&)` the inverse. `run_guarded(SerialQueue&, Priority, task, on_throw)` and `run_guarded(QThreadPool&, task, on_throw)`. `detail::guarded_fetch<R>` (the jobs' tasks) and the catalog settle use it. The CLI's `diagnosed(make)` pre-builds both `Ending`s, so its out-of-memory path does not allocate; `thrown_diagnostic` switches over `Thrown` exhaustively; `cli::guarded` is gone | One guard for every layer, with the narrowest type that says what happened; the CLI keeps its tokens. |
| Qt Concurrent private to providers | Public | `run_guarded(QThreadPool&, …)` and the jobs' pool tasks are templates in public headers; their users compile `QtConcurrent::run`. |
| `SerialQueue`: `stop()` cancels the running task's promise | No `stop()`. `post()` returns `Posted<T>{result, stop}`; `TaskStop::cancel()` takes a queued task out at once or cancels the running task only if it is that one, under the queue's mutex; `drop_if_queued()` does only the first; `clear()` and `cancel_all()` for the owner. The worker adds a task's value after clearing the running task, so a stop never lands on a future finished with a value | A stop that landed on a finished future would mark it cancelled, and a context continuation not yet run would then be dropped though the value is there. `cancel()` on a task's own future, which the owner may also use, has that window. Per-task stops serve Add data's per-file Cancel. |
| `SerialQueue` destructor: drains, cancels nothing | `OnDestroy { drain, cancel }` and a thread name, both required. The destructor marks the queue closing first; a later post comes back finished cancelled. The worker runnable is made once and the pool's thread never expires. Adding a value that throws ends the process | The netCDF queue cancels at teardown, the settings writer drains; a debugger tells the threads apart; a task that reposts itself cannot keep the join alive; no allocation in the worker's noexcept frames. |
| `SerialQueue::post` takes `T(StopToken)` | It also requires the task to be `noexcept`; a task that may throw goes through `run_guarded` | Nothing may escape the queue's thread. |
| `CatalogStore::refresh` returns the build head and the settled result separately | `CatalogRefresh<P>{RefreshStop stop; ProgressView progress; QFuture<Refreshed<P>> settled}`; `Refreshed{expected<Accepted<P>, RefreshProblem> outcome; Trail trail}` | `RefreshStop` only cancels: no owner reads or chains on the build, whose value belongs to the settle. An accepted catalog and its write error exist only together. |
| Test support moves to `tests/support` (G0, given to GP) | `mov::test_providers`, a static library in `tests/support/providers/` with headers under `mov/test/providers/`, built with the Qt layers; `local_http_server` and `live_client` stay in `tests/providers` | The Qt-free `mov::test_support` stays Qt-free; only the providers' tests use the local server. |
| `[stress]` cases run "by name" | Hidden (`[.][stress]`) in `mov_providers_tests`, and the ctest test `mov_providers_stress` (label `qt`) runs them in every Qt preset. Repeat with `ctest --preset dev-qt -R '^mov_providers_stress$' --repeat until-fail:200` | A separate ctest name is what `--repeat` needs, and the cases cost about a second. |
