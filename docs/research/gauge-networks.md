# Candidate gauge networks with public real-time APIs

Status: **research, not a plan** (2026-12-19). Collected for later work; no network here is
scheduled. Facts were checked against official documentation or live API probes on that date
and may have changed since; recheck before building a provider (CLAUDE.md). Decision 105 in
`docs/rearchitecture-plan.md` §6 covers what this means for the design today.


Research date: 2026-12-19/20. "Live-probed" means I called the endpoint with curl during this research and saw the response. "Doc" means read from official documentation. "Unverified" means I could not confirm it. WebFetch could not render several Swagger/JS doc pages, so many facts come from live API responses instead.

Licence notes are my reading of the published terms, not legal advice. Anything not stated by the publisher is marked unverified.

## 1. Ranked shortlist

| # | Network | One line |
|---|---|---|
| 1 | **NOAA NWPS API** (US) | Observed and forecast stage/flow for the NWS gauge network, keyless JSON, official OpenAPI, and the only source of NWS flood-stage forecasts. Effort S. |
| 2 | **ECCC Hydrometric** (Canada, MSC GeoMet OGC API) | 2,627 real-time stations (live count), keyless, OGC API Features JSON plus a `hydrometric-realtime` collection. Effort S (M for paging). |
| 3 | **UK Environment Agency flood-monitoring API** | 5,561 stations including 176 tide gauges, 15-minute readings, OGL v3, no key, clean JSON. Effort S. |
| 4 | **PEGELONLINE** (Germany WSV) | 788 stations (live) incl. North Sea tide gauges, 1-minute-to-15-minute JSON, DL-DE-Zero, no key. Limited to 31 days of history. Effort S. |
| 5 | **Hub'Eau Hydrométrie** (France) | About 5,000 stations, level and discharge, 5-minute real time with 1-month history, daily history back to 1900. Effort S–M (cursor paging). |
| 6 | **Kartverket tide API** (Norway) | Observed, predicted and total water level for 24 gauges and any coastal point, CC BY 4.0, no key. XML, so effort S–M. |
| 7 | **DFO/CHS IWLS** (Canada tides) | 708 stations in the catalogue, observed (`wlo`), predictions (`wlp`, `wlp-hilo`) and benchmarks via Swagger-documented JSON. The licence bars commercial derivative products. Effort M. |
| 8 | **IOC Sea Level Station Monitoring Facility** | The one global one-stop shop for real-time tide gauges. v2 needs a free API key. Licence and rate limits not found. Effort M. |
| 9 | **NZ Hilltop servers** (regional councils) | One XML protocol covers about a dozen councils (GWRC alone lists 3,187 sites). Licences vary per council. Effort M for the first, then small per council. |
| 10 | **Irish OPW waterlevel.ie** | GeoJSON latest plus per-station CSV, CC BY 4.0, but OPW asks users to email first, and republishing is limited to stations numbered 1-41000. Effort S. |

Next tier (worth it later): UHSLC ERDDAP (global hourly/daily tide gauges, S); BoM Water Data Online KiWIS (flaky in probe, not real time, M); USACE CWMS Data API (M, large and complex); Rijkswaterstaat WaterWebservices (M, docs and terms unclear); EMODnet Physics and IOOS ERDDAP servers (M, ERDDAP dataset zoo).

Not recommended: NERRS CDMO, Contrail/FIMAN, JMA/MLIT Japan, Puertos del Estado, WaterNSW/MHL, TCOON, ISPRA, SHOM (see section 3).

### Biggest caveats

- **Contrail/FIMAN:** there is no public, documented endpoint. OneRain ships "Data Exchange API" PDFs to customers, access is per instance, and FIMAN returned 403 to a scripted request. One Contrail integration would not give us several states without per-site agreements. I could not verify the API URL, auth or terms.
- **NWPS overlaps USGS and CO-OPS.** Dedupe by NWS LID versus USGS site number. NWPS flow units are kcfs, and missing values use `-999` in `secondary` (a legacy sentinel to convert at the parser boundary).
- **History is short** for the European real-time APIs: PEGELONLINE 31 days, EA about 4 weeks (CSV archive for older), Hub'Eau 1 month for real-time, OPW 35 days.
- **CHS IWLS licence** forbids "derivative products for commercial purposes, sale or profit" and the data may not be re-licensed. A free GPL desktop app is arguably fine, but the owner should decide.
- **Several national agencies forbid or restrict redistribution** (NERRS, Puertos del Estado, MHL). Do not build on those without written permission.

## 2. Comparison table

| Network | Measures | Stations | Format | Auth | Licence | History | Station list | Effort |
|---|---|---|---|---|---|---|---|---|
| NWPS | stage, flow, forecasts, flood categories | thousands (count unverified) | JSON | none | NOAA, terms unverified | observed about 30 days in response sample (2026-11-20 onward) | `/gauges` | S |
| ECCC | stage, discharge | 2,627 real-time | GeoJSON, OGC API | none | Open Government Licence Canada (unverified) | real-time 30 days (unverified); daily means long | `hydrometric-stations` | S–M |
| UK EA | river/tide level, flow, rainfall | 5,561 (176 tide) | JSON, CSV | none | OGL v3 | about 4 weeks via API, CSV archive | `/id/stations` | S |
| PEGELONLINE | river and tide level, forecasts | 788 | JSON, CSV | none | DL-DE-Zero-2.0 | 31 days | `stations.json` | S |
| Hub'Eau | level (H), flow (Q) | about 5,000 | JSON, CSV, GeoJSON | none | unverified (Licence Ouverte expected) | 1 month RT, daily from 1900 | `stations` | S–M |
| Kartverket | observed, predicted, total water level | 24 gauges plus any point | XML | none | CC BY 4.0 | decades (older via CMEMS) | location query | S–M |
| CHS IWLS | water level, predictions, benchmarks | 708 | JSON | none | CHS licence (non-commercial derivative limits) | long (holdings endpoint) | `/stations` | M |
| IOC SLSMF | sea level, many sensors | about 1,000+ (count unverified) | JSON, XML, ASCII | free API key (v2) | unverified | v1 30-day or 150k records per request | `/v2/stations` | M |
| Hilltop (NZ) | level, flow, rain, met | GWRC 3,187 sites | XML | none (typical) | varies, HBRC CC BY 4.0 | to 1979 on a sample site | `SiteList` | M |
| OPW Ireland | river and tide level | hundreds (count unverified) | GeoJSON, CSV | none, but email OPW | CC BY 4.0, republish limits | 35 days | latest GeoJSON | S |
| UHSLC | sea level hourly/daily | about 500 (unverified) | ERDDAP CSV/JSON | none | attribution, SANHO restriction | decades | ERDDAP | S |
| BoM WDO KiWIS | water levels, flow | national, thousands | JSON KiWIS | none | CC BY 3.0 AU | long, daily updates | `getStationList` | M |
| CWMS | reservoirs, levels, flow | large | JSON | none for read | US Gov work (unofficial) | long | `/locations` | M–L |
| Rijkswaterstaat | water level, tide, waves | 450+ points | JSON POST | none (unverified) | unverified | long | `OphalenCatalogus` | M |
| EMODnet Physics | sea level, waves, met | European | ERDDAP | none | CC BY expected, per dataset | varies | ERDDAP | M |
| SECOORA ERDDAP | regional ocean obs | 2,052 datasets | ERDDAP | none | per dataset | varies | `allDatasets` | M |

## 3. Per-network sections

### 3.1 NOAA National Water Prediction Service (NWPS) API

- **Measures:** stage and flow, observed and forecast, ratings, reach streamflow (NWM). Observed series carry `primaryName` (Stage, ft) and `secondaryName` (Flow, kcfs).
- **Stations:** gauges with NWS location IDs (LID) across the US. Total not measured, because the unbounded `/gauges` request timed out. Unverified count.
- **API:** `https://api.water.noaa.gov/nwps/v1/`. Swagger 2.0 at `https://api.water.noaa.gov/nwps/v1/docs/swagger.json` (live-probed). Paths: `/gauges`, `/gauges/{identifier}`, `/gauges/{identifier}/stageflow`, `/stageflow/{product}`, `/ratings`, `/riverflow`, `/reaches/{reachId}`, `/reaches/{reachId}/streamflow`, `/monitor`. Docs UI: `https://api.water.noaa.gov/nwps/v1/docs/`. Flyer: `https://www.weather.gov/media/owp/oh/docs/NWPS_API_Flyer_V6.pdf` (not read, binary).
- **Station list:** `GET /gauges?bbox.xmin=...&srid=EPSG_4326` returns lid, name, RFC, WFO, state, lat/lon, `pedts` (live-probed). Use bbox queries.
- **Resolution/latency:** 5-minute and 15-minute observations (sample showed 5-minute spacing). Issued time was within minutes of now.
- **Datum/units:** feet and kcfs. Flood stage categories per gauge. Datum metadata via `/gauges/{id}` (not inspected).
- **Auth/limits:** none. Rate limits not documented. A HEAD request returned 501. Be polite and cache.
- **Licence:** NOAA/NWS public data (typically US Government work). I did not find a dedicated terms page. Unverified. Contact `nws.nwc.ops@noaa.gov` from the Swagger info.
- **Reliability:** versioned (`v1`, API version 1.0.0). No status page found.
- **Effort: S.** Plain JSON, bbox catalog, time series per gauge. Needs sentinel conversion (`-999`) and LID-to-USGS dedupe.

### 3.2 ECCC Hydrometric (MSC GeoMet OGC API)

- **Measures:** water level, discharge. Collections (live-probed list): `hydrometric-stations`, `hydrometric-realtime`, `hydrometric-daily-mean`, `hydrometric-monthly-mean`, `hydrometric-annual-statistics`, `hydrometric-annual-peaks`.
- **Stations:** 2,627 flagged `REAL_TIME=1` (live count).
- **API:** `https://api.weather.gc.ca/collections/hydrometric-stations/items?f=json`. Standard OGC API Features, so `bbox`, `datetime`, `limit`, `offset` apply. Station properties include `VERTICAL_DATUM`, `REAL_TIME`, `DRAINAGE_AREA_GROSS`.
- **Datum:** per-station vertical datum field.
- **Auth:** none.
- **Licence:** Environment Canada data is normally under the Open Government Licence – Canada. I did not fetch the exact terms. Unverified.
- **Effort: S–M.** Paging and the OGC filter syntax are the only work. Complements CHS IWLS for rivers.

### 3.3 UK Environment Agency flood-monitoring API

- **Measures:** river level, flow, tidal level, groundwater, rainfall.
- **Stations:** 5,561 stations returned by `/id/stations?_limit=10000`, of which 176 are `type=TideGauge` (live counts).
- **API:** `https://environment.data.gov.uk/flood-monitoring/`. Reference: `https://environment.data.gov.uk/flood-monitoring/doc/reference`. Tide gauge page: `https://environment.data.gov.uk/flood-monitoring/doc/tidegauge`. Version 0.9, "Status: Beta service" (live metadata).
- **Format:** JSON (default), CSV, RDF, Turtle.
- **Endpoints:** `/id/stations`, `/id/stations/{id}/readings`, `/id/measures/{id}/readings`, `/data/readings?latest`. Filters: `latest`, `today`, `date`, `startdate`/`enddate`, `since`, `_limit` (default 500, max 10,000).
- **Resolution/latency:** 15-minute readings, data reaches the agency once or twice a day for some gauges, more often in floods.
- **History:** about 4 weeks on the API, daily CSV archive at `/flood-monitoring/archive`.
- **Datum/units:** measure IDs encode datum, e.g. `E70039-level-tidal_level-Mean-15_min-mAOD` (metres above Ordnance Datum).
- **Auth/limits:** none. No explicit rate limit, but they ask clients to poll `readings?latest` every 15 minutes rather than per station.
- **Licence:** Open Government Licence v3.0. Required attribution: "this uses Environment Agency flood and river level data from the real-time data API (Beta)".
- **Reliability:** the "Beta" label has persisted for years. One of my requests timed out once (timeout 25 s). Treat it as slow-but-stable.
- **Effort: S.**

### 3.4 PEGELONLINE (WSV, Germany)

- **Measures:** water level (W), discharge, tide gauges on the North Sea and Baltic coasts, forecast series for some stations.
- **Stations:** 788 (live `stations.json`).
- **API:** `https://www.pegelonline.wsv.de/webservices/rest-api/v2/`. Guide: `https://www.pegelonline.wsv.de/webservice/guideRestapi`. Endpoints: `stations.json` (`includeTimeseries`, `includeCurrentMeasurement`, `waters`), `stations/{uuid}/W/currentmeasurement.json`, `stations/{uuid}/W/measurements.json?start=P15D`.
- **Format:** JSON, CSV, PNG.
- **Resolution:** 15-minute (sample from a tide-affected gauge showed 15-minute steps).
- **History:** 31 days.
- **Units:** station "W" is in cm, relative to the gauge zero (PNP), which each station defines. Datum must come from timeseries metadata (not checked).
- **Auth/limits:** none. No rate limit stated. ETag, `Cache-Control` supported.
- **Licence:** DL-DE->Zero-2.0 (no attribution required). Data is "unverified raw data" with no warranty.
- **Effort: S.**

### 3.5 Hub'Eau Hydrométrie (France)

- **Measures:** water height (H) and discharge (Q); elaborated daily/monthly means and extremes.
- **Stations:** about 5,000 (doc). Live probe of `observations_tr` for one station returned 17,006 rows (one month).
- **API:** `https://hubeau.eaufrance.fr/api/v2/hydrometrie/` with `sites`, `stations`, `observations_tr`, `obs_elab`. Docs: `https://hubeau.eaufrance.fr/page/api-hydrometrie`. v1 was retired 2025-05-05, v2 released 2024-10-15.
- **Format:** JSON, GeoJSON, CSV. Cursor pagination for observations.
- **Resolution/latency:** refreshed every 5 minutes, 1-month rolling real-time history, elaborated series back to 1900 for some stations.
- **Auth/limits:** none, no per-user limit stated (load about 10 calls/s average). Max URL length 2,083.
- **Licence:** not on the page I read. The linked "Conditions générales d'utilisation" were not fetched. Unverified (Licence Ouverte is the usual French open-data licence).
- **Reliability:** versioned, recent deprecation handled with notice.
- **Effort: S–M.**
- **Note:** the coastal side (tide gauges) is separate (see SHOM below). Hub'Eau is rivers only.

### 3.6 Kartverket tide and water level API (Norway)

- **Measures:** observed water level, predicted tide, total level, forecast, vertical reference levels.
- **Stations:** 24 permanent gauges. Predictions for almost any coastal point.
- **API:** `https://vannstand.kartverket.no/tideapi.php?...` (the old `api.sehavniva.no` host is retired). Docs: `https://vannstand.kartverket.no/tideapi_en.html` and the protocol PDF (rev June 2025). Overview: `https://kartverket.no/en/api-and-data/tidal-and-water-level-data`.
- **Format:** XML (live-probed: `<tide><locationdata>...<data type="observation" unit="cm" qualityFlag=...>`). Includes `reflevelcode` (CD = chart datum) and quality classes.
- **Auth:** none, registration not required. Do not poll excessively. Status: `status.kartverket.no`.
- **Licence:** CC BY 4.0, credit Kartverket / the Norwegian Mapping Authority, Hydrographic Service.
- **Effort: S–M.** XML parsing and a hard-coded 24-station list (the catalogue is not exposed as an endpoint that I found).

### 3.7 DFO/CHS Integrated Water Level System (IWLS), Canada

- **Measures:** observed water level (`wlo`), predictions (`wlp`), high/low (`wlp-hilo`), plus benchmarks, tide tables, monthly and daily means.
- **Stations:** 708 returned by `/api/v1/stations` (live; includes non-operating ones, check `operating`).
- **API:** `https://api-iwls.dfo-mpo.gc.ca/api/v1/` (OpenAPI at `/v3/api-docs`, Swagger UI at `/swagger-ui/index.html`). Version 1.3.1. Paths include `/stations/{id}/data`, `/stations/data/latest`, `/stations/{id}/metadata`, `/stations/{id}/holdings`, `/benchmarks`.
- **Format:** JSON.
- **Auth:** none.
- **Licence:** CHS Licence Agreement (`https://www.tides.gc.ca/en/licence-agreement`): non-exclusive, the data "is not intended to be used … for producing derivative products for commercial purposes, sale or profit", copyright remains with the Crown, and it may not be sold, licensed or given to third parties. Terms: DFO terms and conditions. **Owner decision needed**: a free app is plausibly allowed, but check the redistribution clause (we must not bundle or cache-and-serve).
- **Effort: M.** Time-series code selection per station, 3-day-style window limits (limits not verified).

### 3.8 IOC Sea Level Station Monitoring Facility (VLIZ)

- **Measures:** real-time sea level from several sensors per station (rad, prs, flt, enc, bub ...), DART buoys, with QC flags in v2 research endpoint.
- **Stations:** global, thousands of sensor feeds (count not stated on the pages read). v1 `stationlist` worked without a key in my probe and returned entries such as Aarhus (code `aarh`, country, lat/lon, sample interval).
- **API:** v1 `https://www.ioc-sealevelmonitoring.org/service.php`. v2 and docs at `https://api.ioc-sealevelmonitoring.org/` with `/v2/doc`, `/v2/stations`, `/v2/stations/{code}`, `/v2/research/stations`. Documentation repo: `https://github.com/SLSMF/API-Documentation` (MIT-licensed repo, not the data).
- **Format:** v1 JSON/XML/ASCII; v2 JSON (OpenAPI).
- **Auth:** v2 requires a registered account and an API key (group "gauges_API"). v1 station list worked anonymously, v1 data limits: 30 days or 150,000 records per request.
- **Rate limits and licence:** not stated on the pages read. Unverified. The service page says the API is the recommended route for bulk data or data older than 30 days and is not for long-term MSL.
- **Effort: M.** Key management is the issue. Embedding a shared key in a desktop app is probably disallowed; each user would need their own key. Ask VLIZ.

### 3.9 New Zealand Hilltop servers

- **Measures:** level, flow, rainfall, temperature and more, per council.
- **Stations:** GWRC `Data.hts` returned 3,187 `<Site>` entries (live).
- **API:** `https://hilltop.gw.govt.nz/Data.hts?Service=Hilltop&Request=SiteList|MeasurementList|GetData`. The three-level request pattern is described by the HilltopCrawler README (`https://github.com/Greater-Wellington-Regional-Council/Environmental-Outcomes-Platform`). Hawke's Bay: `https://hbrc.govt.nz/our-council/open-data/time-series-data`. A sample `MeasurementList` showed `From 1979-03-16` to now, units mm.
- **Format:** XML.
- **Auth:** none on GWRC. Hawke's Bay's Hilltop endpoint returned a Cloudflare 522 in my probe, and Environment Canterbury's `data.ecan.govt.nz` URL I tried returned an HTML page, so each council has its own base URL. Unverified for others.
- **Licence:** varies by council. Hawke's Bay is CC BY 4.0 (doc). GWRC unverified.
- **Effort: M** for the first council, then S per additional council (base URL plus site filters). A council list must be curated by us.
- **Not verified:** LINZ tide predictions API (page returned 403) and NIWA. Do not cite them.

### 3.10 Ireland OPW waterlevel.ie

- **Measures:** water level, temperature, Ordnance Datum level sensors (`0001`, `0002`, `OD`).
- **API (doc):** `https://waterlevel.ie/page/api/`. GeoJSON of latest readings (`/geojson/latest/`, live-probed, one feature per station and sensor with `datetime`, `value`, `err_code`), and per-station CSV at `/data/{day|week|month}/{station5}_{sensor}.csv`.
- **Resolution/latency:** site refreshes about every 5 minutes, each station about every 15 minutes. UTC.
- **History:** "month" is 35 days. Longer history is on the separate Hydro-Data service.
- **Auth/limits:** none, but OPW asks API users to email `waterlevel@opw.ie` with intent, IP and URL. Do not bulk download more than every 15 minutes. They may block heavy users.
- **Licence:** CC BY 4.0. Only stations 00001–41000 may be republished.
- **Effort: S.**

### 3.11 UHSLC (University of Hawaiʻi Sea Level Center)

- **Measures:** global sea level at hourly and daily resolution, "Fast Delivery" (about 1-2 months behind the research set) and "Research Quality".
- **API:** ERDDAP at `https://uhslc.soest.hawaii.edu/erddap/tabledap/` (live: `global_hourly_fast`, `global_daily_fast`, `global_hourly_rqds`, `global_daily_rqds`, `global_hourly_gesla`). Pages: `https://uhslc.soest.hawaii.edu/data/`.
- **Auth:** none.
- **Licence:** "all rights reserved" footer. For South African stations SANHO asks downloaders to request permission by email. Unverified otherwise.
- **Effort: S** with a generic ERDDAP client, which would also serve EMODnet and IOOS servers.

### 3.12 Australia: Bureau of Meteorology Water Data Online (KiWIS)

- **API:** `http://www.bom.gov.au/waterdata/services?service=kisters&type=queryServices&request=getStationList&datasource=0&format=json` worked without a key (live: returned `Cotter R. at Gingera`). `getTimeseriesList` returned `DatasourceError: Error connecting to WDP` in my probe, so the time-series side may be unstable.
- **Doc pages:** `https://www.bom.gov.au/waterdata/wiski-web-public/about.htm` and `faq.htm`. SOS2 service documented as well.
- **Licence:** CC BY 3.0 Australia (search result). Contact `waterdatasupport@bom.gov.au`.
- **Caveats:** the Bureau says WDO does not display real-time data (agencies supply daily). BoM does not check supplied data quality. I did not find a documented KiWIS access policy.
- **Effort: M.** The same KiWIS dialect is used by SEPA (Scotland) and other agencies, so one KiWIS client could cover several. SEPA reference: `https://timeseriesdoc.sepa.org.uk/api-documentation/api-function-reference/` (not read in depth).
- **Not recommended:** BoM tide pages (the ABSLMP URL redirected, no API found), and WaterNSW (`realtimedata.waternsw.com.au` returned 403, no docs found). MHL data licence is "Not Specified" or Crown copyright by permission only, with no documented API.

### 3.13 USACE CWMS Data API

- **API:** `https://cwms-data.usace.army.mil/cwms-data/` (live: `/offices` and `/locations` respond). Swagger: `.../swagger-ui.html`. Docs: `https://cwms-data-api.readthedocs.io/`. Time series names follow `Location.Parameter.Type.Interval.Duration.Version`. My guessed series name returned "Not found", so discovery needs `/timeseries/group` or `/catalog`.
- **Measures:** reservoir elevation, pool, flow, precipitation, gates.
- **Auth:** none for reads, API key for writes.
- **Licence:** OpenAPI mirrors say "Public Domain/CC0" or "US Government Work" (unofficial). Unverified from the agency.
- **Effort: M–L.** A large and USACE-specific series naming scheme. USACE RiverGages (`rivergages.mvr.usace.army.mil`) was not verified, and is superseded by CWMS in most districts.

### 3.14 Rijkswaterstaat WaterWebservices (Netherlands)

- **Measures:** water level, tide, waves, temperature, discharge. More than 450 fixed points (Rijkswaterstaat page).
- **API:** POST JSON to `https://waterwebservices.rijkswaterstaat.nl/ONLINEWAARNEMINGENSERVICES_DBO/OphalenWaarnemingen` and `OphalenLaatsteWaarnemingen`; catalogue at `METADATASERVICES_DBO/OphalenCatalogus/`. Request shapes come from the community guide `https://rijkswaterstaat.github.io/wm-ws-dl` (the guide says it is no longer maintained). Current docs: `https://www.rijkswaterstaatdata.nl/waterdata/`.
- **Probe result:** my POST was redirected (HTTP 301) to a page titled "waterwebservices-overschakeling" (switch-over). That suggests the service is migrating. Unverified status. I could not confirm the new endpoint, auth or licence.
- **Effort: M** if the new service is stable. Re-check before committing.

### 3.15 EMODnet Physics and Copernicus Marine (Europe-wide)

- **EMODnet Physics ERDDAP:** `https://erddap.emodnet-physics.eu/erddap/` (HTTP 200 in probe). Sea level datasets such as `ERD_EP_SLEV_NRT_5m` and `ERD_EP_SLEV_NRT_60m`, which aggregate EuroGOOS, IOC, GLOSS, UHSLC FD and JRC TAD networks. Licence: CC-BY encouraged, per dataset (check each). No rate limits found. Effort M, and a generic ERDDAP client reduces it.
- **Copernicus Marine in situ sea level** (`INSITU_GLO_PHY_SSH_DISCRETE_NRT_013_059` and MY_013_053): NetCDF via the Copernicus Marine toolbox/STAC, free account needed. I did not find the NRT product page. Unverified. Effort L (NetCDF plus auth). Not a good fit for a lightweight HTTP JSON/CSV fetcher.

### 3.16 IOOS regional ERDDAP servers (SECOORA, NERACOOS)

- **SECOORA:** `https://erddap.secoora.org/erddap/` responded, with 2,052 datasets in `allDatasets` (live).
- **NERACOOS:** `https://erddap.neracoos.org/erddap/` timed out in my probe (30 s). Treat as unverified.
- **Licence/auth:** none for access, but licensing is per dataset (check the `license` attribute). Many datasets duplicate NDBC and CO-OPS.
- **Effort: M**, mostly dataset curation. Best handled through a generic ERDDAP provider that also covers UHSLC and EMODnet.

## 4. Not recommended

| Network | Reason |
|---|---|
| **OneRain Contrail / NC FIMAN** | OneRain documents a "Contrail Data Exchange API" (Get Data and Post Data methods) only as PDFs in its Elements360 customer knowledge base (`https://help.elements360.aem.eco/`). I could not retrieve the PDFs, so the URL scheme, auth and terms are **unverified**. Each Contrail instance is hosted by its agency, so access is per site. `fiman.nc.gov` returned HTTP 403 to a scripted request. FIMAN has 650+ gauges (NC Emergency Management page), many mirrored by USGS and NWS, which we already cover. Do not scrape the site. If we want it, ask NCEM or OneRain for a written API agreement. |
| **NERRS CDMO** | SOAP web service that requires prior authorisation and a registered static IP. Terms say NERRS data "should not be archived by outside sources for distribution". Request caps are 1,000 and 100 records. A desktop app cannot present a static IP. |
| **Japan: JMA, MLIT** | JMA publishes tide observations on web pages (about 189 stations in real time) and historical files. I found no documented API. MLIT's real-time river data is distributed under a paid, closed-network service via the River Information Center. The public sites are not meant for automated use. Terms not verified. |
| **Puertos del Estado (Spain, REDMAR)** | Network of 41 gauges, but the only terms I found (the download service guide) say data may not be transferred to third parties. No public real-time API found. Ask first. |
| **WaterNSW / MHL (NSW)** | 403 on the WaterNSW realtime site, no API docs found. MHL licence "not specified" or by permission only. |
| **TCOON (Texas)** | Real-time data is already shown on NOAA Tides and Currents, so CO-OPS covers it. A station page says the network was unfunded from 2014 (that page's date is 2009, so status is unclear). No documented API. |
| **ISPRA Italy** | Real-time data appears on `mareografico.it` under an "open licence" and as Linked Open Data, but no documented API or licence version found. |
| **SHOM / REFMAR (France tides)** | An API exists at `services.data.shom.fr/maregraphie/service/...` and docs are on the SHOM support site, but I could not read the parameters or licence. One catalogue record says an account is required. Unverified. Worth another pass: it is the main French tide source, and a Licence Ouverte is expected. |
| **NIWA / LINZ (NZ)** | The LINZ tide API page returned 403 to my fetch. Unverified. |

## 5. Suggested build order

1. **NWPS**, **EA**, **PEGELONLINE**, **Hub'Eau**, **OPW**, **Kartverket**, **ECCC**: each is one keyless HTTP fetcher with a station endpoint.
2. **Generic ERDDAP provider** (UHSLC, EMODnet, SECOORA) and **KiWIS provider** (BoM, SEPA).
3. **IWLS** after the owner decides on the licence, and **IOC SLSMF** after asking VLIZ about key use and licence.
4. **Hilltop** once we pick a few councils with clear open licences.

## 6. Sources checked

- NWPS Swagger: https://api.water.noaa.gov/nwps/v1/docs/swagger.json
- EA reference: https://environment.data.gov.uk/flood-monitoring/doc/reference
- PEGELONLINE guide: https://www.pegelonline.wsv.de/webservice/guideRestapi
- Hub'Eau: https://hubeau.eaufrance.fr/page/api-hydrometrie
- Kartverket: https://kartverket.no/en/api-and-data/tidal-and-water-level-data
- CHS IWLS: https://api-iwls.dfo-mpo.gc.ca/v3/api-docs and https://www.tides.gc.ca/en/licence-agreement
- ECCC GeoMet: https://api.weather.gc.ca/collections?f=json
- IOC SLSMF: https://api.ioc-sealevelmonitoring.org/ and https://github.com/SLSMF/API-Documentation
- OPW: https://waterlevel.ie/page/api/
- UHSLC: https://uhslc.soest.hawaii.edu/data/ and its ERDDAP index
- BoM WDO: https://www.bom.gov.au/waterdata/wiski-web-public/about.htm
- CWMS: https://cwms-data-api.readthedocs.io/
- NERRS: https://cdmo.baruch.sc.edu/webservices.cfm
- Rijkswaterstaat: https://rijkswaterstaat.github.io/wm-ws-dl
- EMODnet ERDDAP: https://erddap.emodnet-physics.eu/erddap/
- Greater Wellington Hilltop: https://hilltop.gw.govt.nz/Data.hts
