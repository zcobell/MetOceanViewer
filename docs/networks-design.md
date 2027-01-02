# New gauge networks: design

Status: **design** (2027-01-01); of the packages (§4), N1 is built. Adds gauges
of the US (IOOS), the UK, Germany, Norway, Australia and New Zealand before 5.0. The checklist of files a network touches is
`adding-a-network.md`; the earlier survey is `research/gauge-networks.md`. Where this page and the
survey differ, this page is newer.

Facts marked **(probed)** were seen in live answers on 2027-01-01; **(doc)** is from the agency's own
documentation; **(search)** was read only as an excerpt in a search result; **(unverified)** was not
confirmed. Each package rechecks its facts before it is coded (CLAUDE.md).

## 0. Summary

| Network (token) | Gives | Stations | History | Datum shown by default | State |
|---|---|---|---|---|---|
| Kartverket (`kartverket`) | tide level, predictions | 33 | since about 1990, varies | NN2000 | ready |
| PEGELONLINE (`pegelonline`) | river and coast level, discharge | 740 level, 94 discharge | 31 days | NHN | ready |
| UK Environment Agency (`uk_ea`) | river and tide level, flow | about 3,600 | about 4 weeks | Ordnance Datum | ready |
| IOOS (`ioos`) | water level | 89, or 669 with copies (§3.1) | years, varies | as published | ready, one question |
| GeoNet (`geonet`) | tide level (New Zealand) | 22 | since 2022-10-30 at the latest | gauge's own zero | ready |
| Queensland (`qld_rivers`, `qld_tides`) | river level and discharge; tide level and predictions | 174; about 50 | decades; 7 days | own zero; LAT | ready |
| NZ councils (`nz_councils`) | river level and flow | about 500 flow sites on 7 servers | decades | own zero | licences open |
| Western Australia (`wa_tides`) | tide level | about 25 | to about 3 months ago | LAT | later |
| BoM Water Data Online (`bom`) | river level and discharge, all Australia | 2,828 reporting | decades | own zero | **needs BoM's word** |

Three things decide the shape of the work:

1. The app's datum table cannot hold a station that has a gauge zero and a national datum but no mean
   sea level. Most of the new stations are like that. This changes first (§2.1).
2. Every network now has its own hand-written menu, session entry and CLI entry. Nine more of those is
   too much. The new networks share one path (§2.3), and each then needs a parser, a request plan, a
   catalog build and its table rows.
3. Australia has no single open real-time service we may use today. Queensland does (§3.6).

## 1. What assumes US data today

| Place | Assumption | Breaks for |
|---|---|---|
| `core/datum.hpp`, `DatumTable` | every table contains MSL (`MissingMsl`) | UK, Germany, Australia, New Zealand |
| `core/datum.hpp`, `VerticalDatum` | US datums and tidal levels only | all but IOOS |
| `io/wire/origin.hpp`, `Origin` | a fixed host, always https | NZ councils (many hosts, some http), BoM (http) |
| `fetch/policy.hpp`, `classify` | only NDBC's 404 means "absent"; only CO-OPS' 400 is read | ERDDAP 404 is "no rows"; Tilde 404 is "unknown station" |
| `io/wire/ndbc_xml.cpp` | one flat file of self-closing elements | Kartverket, Hilltop |
| `view::StationChoice`, `QueryState` | the datum menu and `picked_datum` are `coops::Datum` | every network with datums |
| `io/session.hpp` | `SessionView::picked_datum` is `coops::Datum` | same |
| `view::includes_predictions`, D160 | predictions are CO-OPS' | Kartverket, Queensland |
| `view/export.cpp`, `catalog_stem` | an id can be used in a file name | UK ids with spaces and slashes, Hilltop site names |
| `SettingsDialog.qml`, About | names three US agencies; no place for licence text | all |
| catalog refresh | one service per network | NZ councils (one may be down) |

Already right: the country level in the Data panel (D113), `country_table` (has all six countries),
`history_limit.hpp` (`KeepsDays`), the open provider lists (D105), UTC inside, units on every series.

## 2. Shared changes

### 2.1 Datums (core)

Append to `VerticalDatum`, so existing orders stay:

| Enumerator | Token | Meaning | Comparable across stations |
|---|---|---|---|
| `odn` | `ODN` | Ordnance Datum Newlyn | yes |
| `nhn` | `NHN` | Normalhöhennull (DHHN92/2016) | yes |
| `nn` | `NN` | Normalnull, Germany's older datum | yes |
| `nn2000` | `NN2000` | Norway 2000 | yes |
| `ahd` | `AHD` | Australian Height Datum | yes |
| `nzvd2016` | `NZVD2016` | New Zealand 2016 | yes |
| `cd` | `CD` | chart datum, as the agency defines it | **no**: each agency's is different |

`nn` is separate from `nhn`: 103 German level series give NN, and the two differ by centimetres that
vary with place. We do not convert between them. `ahd` and `nzvd2016` have no source yet (§3.5, §3.6).
They are added with the first source that has them, not before.

`DatumTable` becomes "the heights this station knows, above one of them". MSL is the pivot when known;
otherwise the first known datum in enumerator order. `offset(from, to)` keeps its contract.
`height_above_msl` returns `nullopt` for a table without MSL. `MissingMsl` goes away for
`from_heights`; the two callers that need MSL (harmonics, CO-OPS metadata) ask for it themselves.
`core/datum_shift.hpp` needs no change. **Built** (N1; `core-design.md` §2.11): the enumerators with
a source, their labels, the table. The tokens are in the files already, without a number: §2.4
gives it. The harmonics format does not take them.

A stage above a gauge zero stays `stnd`. With an offset in the table the app can show it on the
national datum; without one it can not, and D135 applies as today (drawn, no statistics against a run).

**What the user sees.** The datum field lists the gauge's own zero and every datum its table reaches,
in words: "Ordnance Datum (Newlyn)", "Gauge zero". The default is the national datum when reachable,
because that is what a model run can be compared with (D157); otherwise gauge zero. We never estimate an
offset ourselves.

### 2.2 Wire and fetch

- **Origins as a table.** `Origin` stays an enum; `base`, `host_of`, `policy` and the 404/400 meaning
  move to one row per origin, so a network adds one row. Every origin is https unless its row says
  `http_only`, which needs a comment naming the probe that showed https fails. For such an origin the
  app sends no key and follows no redirect to another host.
- **404 meanings.** A row says what a 404 is: `fail`, `absent` or `read_body` (ERDDAP says in the body
  whether there were no rows or no such dataset).
- **XML.** Generalize `ndbc_xml.cpp` into a small pull scanner in `src/io/wire/xml_scan.*`: nested
  elements, attributes, text, the five named entities and numeric ones, comments, the declaration. It
  refuses DOCTYPE, custom entities, depth over 16 and input over the body cap. No XML library: the
  third-party gate allows nlohmann and zlib only, and a library would bring DTDs we would have to switch
  off. NDBC moves onto it, its tests unchanged. Own fuzz target.
- **CSV.** ERDDAP's `csv0` is rows of time, number, flag. Use the line splitter NDBC's tables use, or a
  20-line one; no general CSV reader.
- **Caching.** Honour `Retry-After` as now. Do not repeat a request for the same station and range
  inside the provider's update interval (15 minutes at the UK, 10 at Kartverket).

Starting limits, per host. Only Kartverket publishes a number:

| Host | In flight | Spacing | Why |
|---|---|---|---|
| ERDDAP IOOS | 1 | 500 ms | shared research server |
| UK EA | 2 | 250 ms | answers take 1 to 13 s (probed) |
| PEGELONLINE | 2 | 200 ms | none published |
| Kartverket | 2 | 200 ms | "about 20 requests per second" (doc) |
| Tilde | 2 | 200 ms | none published |
| Queensland CKAN, Hydstra | 1 | 500 ms | answers of 2 to 10 s (probed) |
| each council server | 1 | 1 s | small servers; a year of one site took 13 s (probed) |

### 2.3 One path for plain gauges

A "plain gauge" network offers, per station, a short list of series and the datums they can be shown on.
That describes all nine networks here. CO-OPS, USGS and NDBC keep their own code.

- **core**: `GaugeCapabilities { std::vector<OfferedSeries> series; DatumTable datums; }`. An
  `OfferedSeries` has a key (the provider's name for it, opaque), a quantity, a unit, the native datum
  if it is a height, `observed` or `predicted`, and first and last times if known. One request type,
  `GaugeRequest<P>`: station, series key, range, datum.
- **io**: one catalog read and write for `GaugeCapabilities`; one session alternative shape,
  `GaugePick<P>`.
- **fetch**: a network supplies a plan (request to URLs) and a decode (body to series). The shared spec
  does chunking, joining, the datum shift and the "no data" answer.
- **view**: `GaugeChoice<P>` and one menu builder from the capabilities. `ObservedOf<P>` written once
  for all of them; `includes_predictions` asks the capabilities.
- **app, CLI**: one template each, instantiated over the provider list.
- **Per network traits**: `NetworkTraits<P>` in `view/network/<token>.hpp` holds label, country, rank,
  history limit, map glyph, station types, attribution text and link. The tables are built from the
  traits over `CatalogProviders`, so the shared files get one line per network.

`picked_datum` becomes `core::VerticalDatum` in `QueryState` and the session. CO-OPS converts at its edge.

Test for the design: a made-up network in `tests/` with two stations, added only through the traits, a
plan and a decode, goes through catalog, fetch, view, session and CLI.

### 2.4 File formats

One minor bump each, landed once with the shared work, for the datum tokens, the general picked datum and
the gauge block: station catalog, series JSON, station netCDF, sessions (D115). No release has gone out,
so later networks add their tokens to the same minor until 5.0. The netCDF `vertical_datum` attribute
takes the new tokens; the IOOS compliance check must still pass.

### 2.5 Map, panel, settings, attribution

- **Colours** may repeat between countries (D113). IOOS needs a fourth US colour: start from violet
  (`#7b3fb5` light, `#b98cf0` dark) with the glyph `sensors`. The values are a proposal; the contrast
  test decides. Elsewhere: coast networks take the CO-OPS blue and `waves`, river networks the USGS
  green and `water_drop`. PEGELONLINE and the UK, which have both, take green.
- **Data panel.** The country level appears by itself once a second country is installed. On first run
  only the locale's country is on (D122), so a US user sees IOOS and nothing else new.
- **Overlapping markers.** Nothing new on the map. Copies at one point already get the "+2" label and
  the Stations-here card (D154, D161), and the card names each row's network. If the IOOS copies stay
  (§6, question 1), the card's rows for IOOS add "copy of NOAA CO-OPS", from the dataset's institution.
- **Attribution.** A "Data sources" list in Settings › About, one row per network from the traits: name,
  required text, licence, link. Details shows a one-line credit under the chart for the network shown.
  Exports carry it: netCDF `acknowledgement` and `license`, and a header line in CSV.
- **History limits.** The Range calendar stops at the limit, and a range that starts earlier shows
  `history_note`: "The Environment Agency keeps about 4 weeks. Data before 4 December are not
  available." No silent cut.
- **Package size.** From USGS' 74 bytes per station compressed, all the new snapshots together come to
  roughly 0.5 MB (estimate).

## 3. The networks

Common to all: the parser gives UTC, optional values and typed errors; each snapshot is made by
`tools/update_station_snapshot.sh` through the app's own catalog build, and refreshed by the app as today.

### 3.1 IOOS

- **Service** ERDDAP, `https://erddap.sensors.ioos.us/erddap`, no key.
- **Station list** Three searches by variable name: `water_surface_above_navd88`, `_mllw`, `_mhhw`
  (208, 873 and 16 datasets, probed). Then one `info/<id>/index.csv` per dataset for the variables and
  their `vertical_datum`. Keep a dataset if a **water level** variable has a real datum; drop "Station
  Datum" and "LOCALSTATIONDATUM" (owner). Keep those with data in the last 60 days.
- **Size** 890 live datasets make 669 stations. **580 of these are IOOS' copies of CO-OPS, USGS and
  NDBC gauges**; 89 are not copies: 35 Everglades, 32 Hohonu, 9 CDIP, 13 others. See question 1.
- **Id rule** The dataset id: `[a-z0-9_-]`, at most 32 characters.
- **Two ids for one gauge** IOOS lists many gauges twice: as `X` and as `ism-<region>-X`, the second cut
  at 32 characters. Merge when exactly two datasets have equal coordinates and one id starts with
  `ism-`. Keep the id without the prefix, always, so that ids do not change; in 3 of 72 pairs compared
  its record was the shorter at one end. Names alone do not work, because the cut ids collide. This
  merges inside IOOS only.
- **Bad positions** A few datasets have latitude and longitude swapped (Sunset Nearshore is at
  -33.99, -77.36). The build drops a station outside the US box; it does not repair it.
- **Request** `tabledap/<id>.csv0?time,<var>,<var>_qc_agg&time>=…&time<…`, operators percent-encoded. A
  year at 12 minutes is 43,000 rows, 200 kB compressed, 0.6 s. Chunk by year.
- **Values** metres, UTC. Missing is an empty field or `-9999`. Flags are QARTOD: 1 pass, 2 not
  evaluated, 3 suspect, 4 fail, 9 missing. Draw 1 to 3; 4 and 9 become gaps. The note says how many were
  suspect or failed.
- **Datums** Only the one it is published on. No conversion, since the service gives no table.
- **Predictions** Not offered, though the CO-OPS copies have them: CO-OPS itself is better.
- **Errors** 404 with `Your query produced no matching results` is an empty answer; 404 `unknown
  datasetID` is a station gone; 400 is our bug.
- **Licence** Free to use and redistribute, not for legal use; publications should name the regional
  association or NOAA. Show that text and the dataset's institution.

### 3.2 UK Environment Agency

England only; the country row says "United Kingdom", the network label says "Environment Agency (England)".

- **Service** `https://environment.data.gov.uk/flood-monitoring`, JSON, no key.
- **Station list** `id/stations?parameter=level` (4,255) and `?parameter=flow` (354). Drop stations with
  no position, closed ones and groundwater: about 3,590 level stations. Three have arrays where a text or
  number belongs: take the first element. `measures` may be one object or an array.
- **Id rule** `stationReference`, 1 to 18 printable ASCII characters. Twenty have a space, `/` or `.`
  (`SU37/63`), so file names escape what is not `[A-Za-z0-9_-]`. An empty one is dropped.
- **Types** `uk_ea.tide_gauge`, `uk_ea.river`. 43 tide sites appear twice, once on Ordnance Datum (mAOD)
  and once in local metres: keep the mAOD one.
- **Quantities** level (`Stage`, `Downstream Stage`, `Tidal Level`, each its own series) and flow in
  m³/s; 21 flow series are Ml/d and are converted. Series with unit `---`, `V` or `mBDAT` are dropped.
- **Request** `id/measures/<id>/readings?startdate=&enddate=&_sorted&_limit=10000`. Four weeks at 15
  minutes is 2,700 rows: one request. `_sorted` is newest first.
- **Values** UTC. A missing value has no `value` member. No quality flags: the data are unchecked.
- **Datums** `mAOD` is on Ordnance Datum already. `m` and `mASD` are above the gauge zero, whose height is
  `stageScale.datum`, **only on the single-station page**: 43 of 53 sampled pages had it. The fetch reads
  that page first and then the readings, so a user's request costs one call more and the catalog refresh
  none. The snapshot carries the offsets as a hint for the datum menu; the maintainer's build reads the
  3,600 pages once, slowly. Default: Ordnance Datum if reachable, else gauge zero.
- **History** About 4 weeks (asked from 20 November, got from 4 December). `KeepsDays{28}`. Most gauges
  send data once or twice a day, so the newest value may be hours old.
- **Errors** An unknown station is HTTP 200 with empty `items`.
- **Licence** OGL v3. Required text: "this uses Environment Agency flood and river level data from the
  real-time data API (Beta)".

### 3.3 PEGELONLINE

Federal waterways only. State gauges (most small rivers) are not in it.

- **Service** `https://pegelonline.wsv.de/webservices/rest-api/v2`, JSON, no key.
- **Station list** `stations.json?includeTimeseries=true&includeCurrentMeasurement=true`: one request, 789
  stations, 740 with level, 94 with discharge.
- **Id rule** the UUID. The docs say numbers and names may change.
- **Types** `pegelonline.river`, `pegelonline.coast` (by water body: Nordsee, Ostsee and the tidal
  estuaries; the list is in the build and tested).
- **Quantities** `W` in cm, or m for `m+NN`; `Q` in m³/s. The forecasts are left out.
- **Request** `stations/<uuid>/W/measurements.json?start=&end=`, `+` encoded. One request; a 1-minute gauge
  gives up to 45,000 rows in 31 days.
- **Values** each time has its own offset (+01:00 or +02:00). No flags: unchecked raw data. A gap is a
  missing row, judged by `equidistance`.
- **Datums** `gaugeZero` with unit `m. ü. NHN` (599) or `NN` (36) gives the offset; `m+NN` series (67) are
  on NN already. 27 have none, and 9 are Austrian or Swiss heights: gauge zero only. `gaugeZero.validFrom`
  is inside the 31 days at times: say so in the note, do not shift earlier values.
- **History** 31 days, `KeepsDays{31}`. An older range is an empty array.
- **Predictions** None as data (the tide curves are pictures).
- **Errors** 404 with a JSON message.
- **Licence** DL-DE Zero 2.0: no credit required. Credit WSV anyway, with "unverified raw data".

### 3.4 Kartverket

- **Service** `https://vannstand.kartverket.no/tideapi.php`, XML only.
- **Station list** `tide_request=stationlist&type=perm` (33), then `stationlevels` for each. 34 requests.
- **Id rule** three capital letters. One type: `kartverket.tide_gauge`.
- **Request** `tide_request=stationdata&stationcode=&refcode=&fromtime=&totime=&datatype=obs|pre&interval=10&tzone=0&lang=en`.
  **A longer range is cut at 366 days without a word** (two years asked, one returned, probed): chunk by
  at most 365 days and check the last time. A year is 3.8 MB before compression. Do not use
  `locationdata`: it is a model of the place and differed by 0.4 cm at Bergen.
- **Values** cm; UTC with `tzone=0`. Only `flag="obs"` and `"pre"` are taken; any other flag is a gap.
  Ignore unknown elements: the docs say the format grows.
- **Datums** `stationlevels` gives CD, LAT, MSL (1996–2014), MLW, MHW, HAT and NN2000 above one
  another. Ny-Ålesund has no NN2000. Fetch on CD and shift here, so changing the datum needs no request. Default NN2000, else MSL.
- **Predictions** yes, including the future: the predicted tide and D160's comparison work as for CO-OPS.
- **History** from `obstime` (Bergen from 1988). Its "last" time is wrong (doc), so use only the first.
- **Errors** HTTP 200 with `<error>`, at the top or inside a `<location>`; a location without `<data>` is
  an empty answer.
- **Licence** CC BY 4.0. Credit "Norwegian Mapping Authority, Hydrographic Service (Kartverket)".

### 3.5 New Zealand

**Coast: GeoNet.**

- **Service** `https://tilde.geonet.org.nz/v4`, JSON, no key. `dataSummary/coastal`: 22 stations, each
  with up to two sensors. `HRMT` and `WKMT` stand on Lake Taupō: type `geonet.lake`; the rest
  `geonet.tide_gauge`. Id: four capital letters. Sensor 40 is the default series, 41 the second.
- **Request** `data/coastal/<id>/water-height/<sensor>/15s/nil/<first>/<last>`. Whole UTC days,
  inclusive, **not today**; today comes from `latest/1d`, `2d`, `7d` or `30d`. So a range that reaches
  now takes two requests, joined.
- **Thinning** Values come every 15 s. Ask the server for means: `aggregationPeriod=1m` up to 3 days, `5m`
  up to a year, `15m` beyond, `aggregationFunction=mean`. A year of 5-minute means is 750 kB (probed).
  The chart says "5-minute means", because a mean flattens a tsunami or a seiche.
- **Datum** Heights are above the sensor's own zero (Auckland reads about 7.4 m). The service's `datum`
  is WGS84, which is the position's. GeoNet's metadata repository has tidal constants but no zero height
  that I found. LINZ publishes readmes for some ports (Wellington's reference mark is 2.306 m on NZVD2016,
  search) and a page on correcting raw readings, but these describe LINZ's own records, and the LINZ site
  refuses programs. So: **gauge zero, no conversion**, until a table is confirmed (question 4).
- **Errors** unknown station 404 `not found`; no data: 200 with `"data":[]`.
- **Licence** CC BY 3.0 NZ. Credit GeoNet as its data policy words it.

**Rivers: the regional councils.** There is no open national service. NIWA's station data are not open for
commercial use (search). LAWA shows council data, and I found no API. Most councils run Hilltop, one XML
protocol.

| Council | Server on 2027-01-01 | Flow sites | Licence of the feed |
|---|---|---|---|
| Greater Wellington | answers, https | 138 | CC BY 4.0 stated for its map data; feed not stated |
| Northland | answers, http | 103 | not found |
| Southland | answers, http | 75 | not found |
| Taranaki | answers, https | 71 | not found |
| Marlborough | answers, http | 52 | not found |
| Gisborne | answers, http | 45 | not found |
| West Coast | answers, https | 23 | not found |
| Waikato | KiWIS, http port 8080 | 47 (58 level) | not found |
| Hawke's Bay | 522 from its gateway | | **CC BY 4.0** |
| Horizons, Tasman, Nelson | time out | | not found |
| Otago | refuses the connection | | not found |
| Canterbury | API behind a sign-up | (132) | not found |
| Auckland | web portal behind a disclaimer page | | not found |
| Bay of Plenty | not reached at the address I tried | | not found |

One probe each from one place; a timeout may be my address or my network.

- **One network, a table of servers.** To a user it is one thing, "Regional councils". A row has the
  council, URL, licence, credit, and the names it uses for level and flow (Southland says `Water Level`
  where others say `Stage`). A council down makes only its own gauges fail; the refresh keeps its old
  entries. Adding a council is a row and a fixture. Separate networks would put 14 rows in the panel.
- **Id** `<council>:<site name>`. Names are up to 62 characters with spaces, `/`, `#`, `@` and brackets.
  Check `StationKey`'s limit; escape in file names.
- **Station list** `SiteList&Location=LatLong&Measurement=Flow`, and the same for level. Level lists also
  hold bores (Wellington has 714 stage sites, 138 with flow), so **take sites that have flow, plus sites
  named in a council's own river or tide collection** (`CollectionList`; Wellington has "River and Stream
  Levels" and "Tide Levels"). Then one `MeasurementList` per site for units and dates.
- **Tide sites** Wellington, Northland and Marlborough have harbour sites. They get the type
  `nz_councils.tide_gauge`.
- **Request** `GetData&Site=&Measurement=&From=&To=`. **Encode a space as `%20`; Hilltop does not read `+`**
  (probed). Chunk by 90 days: a year of 5-minute data was 4.8 MB and 13 s.
- **Values** mm and m³/s as the answer's `Units` says. Times have no zone; they are New Zealand Standard
  Time, +12:00 all year (the newest value fitted that, not summer time). Read the units from every answer.
- **Errors** HTTP 200 with `<Error>`: "No data…" covers both no data and no such site.

**Missing against NOAA and USGS:** no predictions; no national datum on tide gauges or rivers;
GeoNet's record starts in 2022 or later; several regions have no working open server; checks of data
quality vary by council. In return, river data are real time and go back decades.

### 3.6 Australia

**What is possible.** There are two kinds of source: the Bureau of Meteorology (BoM), national but not
cleared, and the states, of which Queensland is clearly open.

**BoM Water Data Online (rivers).** `http://www.bom.gov.au/waterdata/services`, KiWIS, JSON. 6,788 level
stations, 2,828 with data in the last week. Level in m, discharge in m³/s, back to the 1960s, every change
stored (`DMQaQc.Merged.AsStored.1`) plus hourly and daily means, quality codes 10 to 210.

- **Permission.** BoM's web pages answered my requests with a block: the site "does not support web
  scraping", and anyone reaching "Bureau data through automated means … should stop", with a pointer to a
  registered service. The data service on the same host kept answering, and BoM does advertise web
  services (search). The two disagree. I stopped probing. Licences also differ by the agency that owns
  each station (search). **We should not ship this without BoM's word** (question 2).
- **Reliability.** 8 requests over five minutes: 5 answered in under a second, 3 gave HTTP 500 "Could not
  access WDP". The three asked for unusual fields or functions, so they may be refusals and not outages.
  The planned test over a whole session was not done, for the reason above.
- **Freshness.** The newest value was 13 hours old. It is a daily feed, not real time.
- **If allowed:** ids are station numbers, at most 14 characters of `[A-Za-z0-9._-]`. One
  `getTimeseriesList` for the list, `getTimeseriesValues` by year. Gauge zero only: no height of it was
  found. A 500 is retried twice with backoff; then "The Bureau's service did not answer", with a Retry.

BoM's flood warning river heights are faster, but are web pages, covered by the same block. Not used.

**Queensland rivers.** `https://water-monitoring.information.qld.gov.au/cgi/webservice.exe`, Hydstra, JSON.
The answer itself says `CC_40_BY`.

- **List** `get_db_info` on table `site`, type `GQ`, active: 174 stations, one request of 34 kB. Id such as
  `143001C`.
- **Request** `get_ts_traces` with `datasource` `AT`, level 100.00 in m; discharge is made from level by
  asking `varfrom` 100.00 `varto` 140.00, in m³/s. It is near real time (to the last hours) and goes back to
  1958 at the gauge looked at. Times are `yyyymmddHHMMSS` at +10:00; each value has a quality code.
- **Datum** gauge zero. The `elev` field has no datum, and is 0 at many: not used.
- **Errors** HTTP 200 with `error_num` at the top or in the trace (20 invalid station, 126 no data).

**Queensland tides.** The storm tide gauges, through the state's data portal, CC BY.

- **Request** `https://www.data.qld.gov.au/api/3/action/datastore_search` with the site as a filter: no need
  for the 4.7 MB file. 10-minute level, prediction and residual; about 50 live sites. Values are text,
  `-99.000` is missing, times are Unix seconds.
- **Datum** LAT, as the site pages say. Two sites (Boigu, Tewantin) differ from their own prediction by about 1.5 m; leave
  them out until Queensland answers. Karumba has every row twice: accept equal repeats.
- **History** 7 days: `KeepsDays{7}`. Yearly archive files exist for some 70 gauges, but only part can be
  asked by site, and each needs a mapping. Later work.
- **Predictions** yes, for the same 7 days only.

**Western Australia tides.** Text files in a public bucket, one per gauge, about 25 current ones. Clean:
5 minutes, cm, AWST, `-9999`, "LAT, 2.608 m below benchmark HG 7". The one opened was republished on 1 January 2027, yet it
ends on 30 September 2026. Good for hindcasts, not for today. The licence is CC BY for the station layer (search); the files' own
needs asking.

**Others.** Victoria runs the same Hydstra service and it answers; its catalogue entries disagree on the
licence (none, CC BY 3.0, CC BY 4.0), and the archive of the one gauge tried ended 18 days ago (its
telemetry source was not read). WaterNSW blocked the request
outright. South Australia and Tasmania have Aquarius web portals; I did not look for an API. NSW tides
(Manly Hydraulics Laboratory) have no open feed I could confirm. BoM's sea level programme publishes
monthly statistics and hourly files on the blocked site. IMOS was not checked beyond its front page.

**Recommendation for 5.0:** Queensland rivers and tides, labelled as Queensland. Add BoM's rivers when BoM
says yes, and Western Australia as the first addition after that.

**Missing against NOAA and USGS:** until BoM agrees, every state but Queensland. No Australian Height
Datum anywhere. Tides: 7 days of history, and predictions for the same days only. With BoM: no real time.

## 4. Work packages

Sizes: S one sitting for an agent, M a few, L several with a review round between.

| # | Package | Size | After | Reviewers |
|---|---|---|---|---|
| N1 | Datums: new enumerators, `DatumTable` without MSL, labels | M | | ben-deane (lead), sean-parent, jason-turner |
| N2 | Origins as rows, 404 meanings, XML scanner, NDBC moved onto it | M | | neckbeard-nate (lead), bryce-lelbach |
| N3 | Plain gauge path, traits, general picked datum, format minors, the test network | L | N1, N2 | ben-deane (lead), architecture-clarity-reviewer, uncle-bob-martin, bryce-lelbach |
| N4 | Data sources list, credits in Details and exports, file-name escaping | S | N3 | architecture-clarity-reviewer, uncle-bob-martin |
| N5 | Kartverket | M | N3 | neckbeard-nate (lead), bryce-lelbach, conor-hoekstra |
| N6 | PEGELONLINE | S | N3 | same |
| N7 | UK Environment Agency | M | N3 | same |
| N8 | IOOS | M | N3 | same |
| N9 | GeoNet | S | N3 | same |
| N10 | Queensland rivers (Hydstra) and tides (CKAN) | M | N3 | same |
| N11 | NZ councils (Hilltop): Wellington first, then a row each | L | N3, licences | same, plus ben-deane for the server table |
| N12 | BoM rivers (KiWIS; Waikato can reuse it) | M | N3, BoM's answer | same |
| N13 | Western Australia tides | S | N3 | same |
| N14 | End: schemas, docs, `adding-a-network.md` rewritten, package size, live tests | S | each release group | architecture-clarity-reviewer, documentation-reviewer, prose-editor |

- **Side by side:** N1 and N2 share no file. After N3, N4 to N13 each run in their own worktree.
- **What each network owns:** `core/provider/<token>.hpp`, `io/wire/<token>_*.cpp` (JSON in `io/json/`),
  `fetch/<token>_plan.cpp`, its catalog build, `view/network/<token>.hpp`, its tests, fixtures and
  snapshot.
- **What they share:** one line each in the two provider lists, `DataSource`, the origin table, the
  CMake source lists and the color map. These conflict in merges, trivially; merge one at a time.
- **Order of merging:** N5 first, because it uses the most of the shared path (datums, predictions, XML,
  chunks) and has the fewest stations. Then N6, N7, N9, N10, N8. N11 to N13 do not hold 5.0 back.

**Tests, every network:** the parser on recorded answers, trimmed to a few rows: a normal one, an empty
one, each error body, a missing value, a daylight-saving change where times are local. A fuzz target per
parser. A plan test at each limit. A catalog build from a cut station list that holds the odd cases named
in §3. One live test. No fixture holds a personal name or address: some answers carry contact emails
(Kartverket's, Western Australia's); cut them.

**Shared tests:** a datum table without MSL, both ways; the made-up network end to end; a session with a
plain gauge saved and opened; an older reader skipping the new tokens; the scanner against nesting,
entities and cut input; a range partly and wholly before a `KeepsDays` limit.

## 5. Not verified

- The LINZ and BoM documentation pages refused programs; those facts come from search excerpts.
- Whether `https` works for BoM and for the councils reached by http.
- How long GeoNet accepts as one range beyond a year, and whether it has a rate limit.
- UK: whether every `stageScale.datum` is on Ordnance Datum.
- IOOS: how many of the 890 datasets have observed levels, and not only predictions.
- Hilltop quality codes, and the time zone at councils other than Wellington.

## 6. Questions for the owner

1. **IOOS copies.** You decided that a gauge in two networks shows in both. Counted now: 580 of IOOS' 669
   stations are its own copies of CO-OPS, USGS and NDBC gauges. *Recommendation:* leave out datasets whose
   institution is one of those three; that leaves 89 gauges the app does not have. *Without an answer:* your
   decision stands, and all 669 show.
2. **BoM.** Will you write to waterdatasupport@bom.gov.au and ask whether a free desktop program may use the
   web service, and how often? *Recommendation:* yes. *Without an answer:* BoM is not built; Australia is
   Queensland.
3. **NZ councils.** Same letter to the councils whose licence is not stated. *Recommendation:* ask, and ship
   each council when it says yes. *Without an answer:* only councils with a stated licence ship; that is
   Hawke's Bay, whose server was down.
4. **GeoNet heights.** *Recommendation:* ship on the gauge's own zero, and ask LINZ and GeoNet for the
   height of each gauge zero. *Without an answer:* own zero, drawn beside a run but without statistics.
5. **Is Queensland alone enough to say "Australia" in 5.0?** *Recommendation:* yes, if the panel and the
   release notes say Queensland. *Without an answer:* that.
