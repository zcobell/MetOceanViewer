# metocean-data

`metocean-data` is MetOceanViewer's command-line tool. It is driven entirely by flags and never
prompts. This page covers its commands: `convert` and `hwm-stats` (which replaces
MetOceanHWMStats) work on local files; `fetch` (which replaces MetOceanData) and `stations`
use the network.

```
metocean-data --help | --version
metocean-data convert IN -o OUT|- [--format netcdf|imeds|csv|json] [input options]
metocean-data hwm-stats FILE --units ft|m [--with-intercept] [--breaks B1,...,B7]
                             [--format text|json]
metocean-data fetch NETWORK SELECTION --start T --end T -o OUT|- [--format ...]
                             [--units metric|english] [provider options] [run options]
metocean-data stations list|show|build --provider NETWORK [...]
metocean-data stations networks
every command: [--diagnostics text|json] [--quiet] [-h|--help]
```

`NETWORK` is `coops`, `usgs`, `ndbc` or `kartverket`; `stations networks` lists them.

`fetch` and `stations` need the Qt layers: a build without them (the presets without `-qt`)
refuses them with a usage error (exit 2).

**Running it from a package.** Every release package ships `metocean-data` beside the
application (decision 48; layout in `docs/packaging.md`, The command-line tool):

| Package | Run it as | On `PATH` |
|---|---|---|
| Linux AppImage | `./MetOceanViewer-<v>-linux-x86_64.AppImage metocean-data ARGS...` | a link named `metocean-data` to the AppImage: `ln -s /path/to/MetOceanViewer-<v>-linux-x86_64.AppImage ~/.local/bin/metocean-data` |
| macOS DMG | `/Applications/MetOceanViewer.app/Contents/MacOS/metocean-data ARGS...` | add the directory to `PATH` in `~/.zprofile`: `export PATH="/Applications/MetOceanViewer.app/Contents/MacOS:$PATH"` (not a copy or a link elsewhere: the tool finds the bundle's frameworks, plugins and `proj.db` from where it is) |
| Windows installer | `"<install dir>\bin\metocean-data.exe" ARGS...` (default install dir `%LOCALAPPDATA%\Programs\MetOceanViewer`) | not added by the installer: see below |

The AppImage starts the tool instead of the application when its first argument is
`metocean-data` (that argument is dropped) or when it is started through a link named
exactly `metocean-data`. Arguments, standard streams and the exit status pass through
unchanged. To open a file in the application whose name is `metocean-data`, write it as
`./metocean-data`.

On Windows the installer leaves `PATH` alone, because `bin\` also holds Qt's and the other
libraries' DLLs, which programs that search `PATH` for a DLL would then find. Call the tool by
its full path, or define a PowerShell function in your profile:
`function metocean-data { & "$env:LOCALAPPDATA\Programs\MetOceanViewer\bin\metocean-data.exe" @args }`.

A packaged tool finds the station snapshots compiled into it and the `proj.db` the package
ships (as the application does); `MOV_PROJ_DATA` still overrides the latter.

Options take `--name value` or `--name=value`; `-o` and `-h` are the short spellings. An
option may be given once. A value is the next argument even when it starts with a dash
(`--breaks -5,...`, `--variable -h`). Otherwise an argument that starts with a dash is an
option, except a lone `-` and anything after `--`. `--help` or `-h` as an option shows that
command's help, whatever else is on the line. Inputs are files: standard input (`-`) is not
read.

## 1. convert

`convert` reads one station series file, of whatever kind, and writes its stations in the
format asked for. The input's kind comes from its content, never from its name.

| Input |
|---|
| Station netCDF: written by MetOceanViewer 5, a CF discrete-sampling-geometry `timeSeries` file, or a MetOceanViewer 4 file |
| Daily station netCDF (daily values on local calendar days, such as USGS daily means): to station netCDF, CSV (a `date` column) or JSON; IMEDS, whose rows are instants, is a usage error |
| ADCIRC netCDF station output (`fort.61.nc` ...) |
| ADCIRC ASCII station output (`fort.61`, `62`, `71`, `72`, `91`, `dynamicWaterlevelCorrection.61`) |
| D-Flow FM history file (`_his.nc`) |
| IMEDS |

Two kinds of file are usage errors (exit 2) whose message says so:

- a high-water-mark file, which `hwm-stats` takes;
- a session (`.movs`, or `.mvs` of MetOceanViewer 4), which is not a data file. A session of
  MetOceanViewer 4 holds only the paths of its files; convert those.

Any other file is a failure (exit 1): text that is none of these, a netCDF file of another
convention, or another MetOceanViewer format.

**Output.** `-o OUT` names the file, and `-o -` names standard output. The format is
`--format`, or else it comes from the extension of `OUT`: `.nc` (station netCDF,
`docs/station-netcdf.md`), `.imeds`, `.csv` (one row per sample) or `.json`
(`docs/series-json.md`). When both are given and disagree, or neither names a format, it is
a usage error. Standard output takes the text formats only. IMEDS holds one quantity, which
the header's first word names (`MetOceanViewer_water_level`), so a file with several (ADCIRC
velocity or wind) fails there (exit 1); write it as netCDF, CSV or JSON instead. An existing `OUT`
must be a regular file, or a symbolic link to one, which stays: the file it names is written. A
directory, a FIFO or a device is a usage error (use `-o -` to write to a pipe).

**Input options.** Each option applies to some kinds of input. Given for any other kind, it
is a usage error (exit 2) and is never ignored. A required option that is missing is a usage
error too. All of this is checked after the input is detected and before anything is read.

| Option | Station netCDF | ADCIRC netCDF | ADCIRC ASCII | D-Flow FM | IMEDS |
|---|---|---|---|---|---|
| `--stations all\|I,J,...` (0-based indices, distinct, in that order; default all) | optional | optional | optional | optional | refused |
| `--crs EPSG:N` (the CRS of the station coordinates; the files do not say) | refused | required | required | required | refused |
| `--station-axes automatic\|as-written\|exchanged` (whether `x` is the longitude, or `y`) | refused | optional (default: `automatic`) | refused | refused | refused |
| `--cold-start T` (ISO 8601 UTC) | refused | optional (replaces the epoch of `time:units`) | required | refused | refused |
| `--station-file F` | refused | refused | required | refused | refused |
| `--kind elevation\|velocity\|pressure\|wind\|ice\|water-level-correction` | refused | optional (default: the first the file has) | required | refused | refused |
| `--variable NAME` (a variable of the file, or a derived one: `wind_speed`, `2D_current_speed`, ...) | refused | refused | refused | required | refused |
| `--layer N` (from 1) | refused | refused | refused | required for a layered variable, refused for a flat one | refused |

The usage errors that only the input can reveal: a station index past the last station (the
message gives the station count), a `--kind` whose column count is not the file's, a D-Flow
variable the file does not have (the message lists the ones it has), and a layer out of
range. Times are `yyyy-mm-dd[Thh:mm[:ss[.fff]]][Z]`, always UTC. MetOceanData's
`yyyyMMddhhmmss`, which it read as local time, is refused with a hint.

An ADCIRC netCDF file is read for what ADCIRC means (`docs/model-formats.md`): a run in
English units gives feet, except for wind speeds, which are in m s-1 whatever their label
says (`wind_unit_ignored`), and the wind file of a run driven by a wind stress gives
`wind_stress_x` and `wind_stress_y`. The ASCII files say none of this.

Serial runs of ADCIRC write longitude and latitude exchanged, and no attribute says so.
`--station-axes automatic` decides from the positions, and gives a warning when it reads
them as exchanged or cannot tell. Where a value cannot be a latitude, the positions are put
right (`station_axes_exchanged`). Where they lie at the center of the run's projection only
when exchanged, they are read as exchanged (`station_axes_judged_exchanged`). Where the file
does not tell, they are read as written (`station_axes_uncertain`). The option's other two
values settle the matter without a warning.

**Data.** An input without a single sample has no data: exit 3, a `no_data` warning, and
nothing written.

```sh
metocean-data convert fort.61 --station-file stations.txt --kind elevation \
    --crs EPSG:4326 --cold-start 2026-09-01T00:00:00Z -o run.nc
metocean-data convert his.nc --variable waterlevel --crs EPSG:4326 --stations 0,4 -o - --format csv
metocean-data convert observed.imeds -o observed.json
```

## 2. hwm-stats

`hwm-stats` computes the statistics of a model against surveyed high-water marks. `FILE`
has one mark per line: `lon, lat, ground, observed, modeled[, difference[, distance]]`. The
seventh column is written by ADCIRCModules: the distance to the wet node that the modeled
value was taken from. The last two columns are not used. But in a row of seven the sixth
must be modeled less observed (to six decimals). Otherwise the columns mean something else,
for instance an id before the longitude, and the file is refused. A modeled value at or
below -999 counts as dry and is left out.

| Option | |
|---|---|
| `--units ft\|m` | Required: the unit of the file's elevations. The file does not say, and the lengths of the report, the default class breaks and the elevation bound (1e4 m) depend on it; a silent default would mislabel the results. |
| `--with-intercept` | Fit `modeled = slope · observed + intercept`. The default fit goes through the origin, `modeled = slope · observed`, as the application's does at first. |
| `--breaks B1,...,B7` | The seven error class breaks, in `--units`, increasing. Default: -5, -3.5, -1.5, 0, 1.5, 3.5, 5 ft or -1.5, -1, -0.5, 0, 0.5, 1, 1.5 m. |
| `--format text\|json` | The report's format (default: text). |

The text report keeps MetOceanHWMStats's lines and adds the mean error and the error classes:

```
Processed 8 high water marks. [Ignored 2 dry locations]
Regression Line Slope:     1.137363
Regression Line Intercept: 0 (through the origin)
R2, about zero:            0.968864
Mean Error:                0.416667 m
Standard Deviation:        0.944281 m

Error Classes (modeled - observed, m):
  [-inf, -1.5)            0
  ...
  [1.5, inf)              1
  dry                     2
```

With an intercept, its line reads `-0.333333 m`, and R² is `Correlation (R2)`. Through the origin,
R² compares the errors with the heights themselves, not with their spread about the mean, so it is
high for a poor model too: hence "about zero". A value that does not
exist is `n/a`: R² with no degrees of freedom left, or the standard deviation of a single
wet mark. An error on a break counts in the class above it.

The JSON report is one object, `{"format":"metoceanviewer-hwm-stats","version":"1.0",
"unit","marks","wet","dry","fit":"free"|"through_origin","slope","intercept","r_squared",
"mean_error","error_stddev","classes":{"breaks":[7],"counts":[8],"dry"}}`. Lengths are in
`unit`. `intercept` is `null` through the origin. `r_squared` and `error_stddev` are `null`
where the text says `n/a`. Numbers are the shortest text that reads back as the same
double, and the breaks are the numbers given (or the defaults), exactly.

**Differences from MetOceanHWMStats.** The standard deviation divides by n − 1; MetOceanHWMStats
divided by n. Through the origin, R² is the uncentered `1 − SSres/Σy²`, as R and statsmodels
report it, and is called so; MetOceanHWMStats centered the denominator. The fit goes through the origin unless
`--with-intercept` asks for the other, which was MetOceanHWMStats's default. `-f FILE` becomes the
argument, and `-z` is left out; the old spellings are usage errors that say so.
MetOceanHWMStats never said what unit its numbers were in.

**Outcome.** When every mark is dry the outcome is no data: exit 3, with nothing on
standard output. A fit with an intercept needs 2 wet marks. With fewer, or when every
observed value is the same, the run fails (exit 1) and the message says why.

## 3. fetch

`fetch` downloads station data from one provider and writes it as `convert` writes, to a
file or to standard output (`-o OUT|-`, `--format netcdf|imeds|csv|json` or the
extension). It replaces MetOceanData.

```
metocean-data fetch coops SELECTION --product NAME [--interval I] [--datum NAME]
                          --start T --end T -o OUT|-
metocean-data fetch usgs  SELECTION (--parameter CODE [--sublocation NAME] | --series ID)
                          [--daily --statistic mean|min|max|CODE] --start T --end T -o OUT|-
metocean-data fetch ndbc  SELECTION [--column WSPD,PRES,...] --start T --end T -o OUT|-
metocean-data fetch NETWORK SELECTION [--series KEY[,KEY...]] [--datum NAME]
                          --start T --end T -o OUT|-        (every other network)

SELECTION := --station ID[,ID...] | --stations-file F
           | (--bbox W,S,E,N | --near LON,LAT[,KM]) [--type T[,T...]]
run options: [--catalog FILE] [--partial] [--timeout SECONDS] [--dry-run]
             [--api-key-file FILE] [--max-samples N] [--units metric|english]
             [--progress[=always|auto|never]]
```

**Times.** `--start` and `--end` are ISO 8601 UTC times (`2026-09-01T00:00:00Z`); the end is
exclusive. With `--daily` (USGS daily values) they are dates, `YYYY-MM-DD`: a daily value
belongs to a local calendar day, and a time of day there is a usage error.

**Selection.** The stations come from the station catalog: the one compiled into the
program, or the newer one the app has cached, or `--catalog FILE`.

- `--station` and `--stations-file` (one id per line, `#` starts a comment) name stations.
  A station that is not in the catalog, or whose catalog entry does not offer the request,
  is a usage error before any request is sent; the message says what the station does
  serve (its datums, say).
- `--bbox W,S,E,N` takes the stations in the box that offer the request, and `--near
  LON,LAT[,KM]` the nearest one (within KM kilometers). The stations of the area that do
  not offer the request are left out, with one `not_offered` warning that counts them by
  station type, each under the first of its types in the order of the §4 table: `12
  station(s) of the area do not offer the request and were left out (by --type:
  water_level 3, predictions 9)`. When none is left the run ends with no data (exit 3).
- `--type T[,T...]` (decision 90) narrows an area to the stations of any of the given
  types: the tokens, parser and usage errors of `stations list --type` (§4). Without it
  every station of the area is a candidate. Named stations are taken whatever their types,
  so `--type` with `--station` or `--stations-file` is a usage error (exit 2).
- The USGS catalog holds the series of the map's parameters (discharge 00060, gage height
  00065, lake elevations 62620 and 62619). For those it decides; for any other parameter, a
  series by id, or daily values, the site's own series list decides when the fetch runs (a
  site without the series is no data).

**CO-OPS products.** `--product` names one product; `--interval` picks its cadence (the
first listed is the default).

| `--product` | `--interval` | `--datum` |
|---|---|---|
| `water_level` | `6m`, `1h`, `1m` | required |
| `predictions` | `6m`, `1h`, `1m`, `5m`, `10m`, `15m`, `30m` | required |
| `observed_vs_predicted` | `6m`, `1h` | required |
| `air_temperature`, `water_temperature`, `air_pressure`, `humidity`, `conductivity`, `salinity`, `visibility` | `6m`, `1h` | refused |
| `wind_speed`, `wind_direction`, `wind_gust` | `6m`, `1h` | refused |
| `air_gap` | none | refused |

The datums are `mhhw`, `mhw`, `mtl`, `msl`, `mlw`, `mllw`, `navd88` (also `NAVD`), `stnd`
and `igld85` (also `IGLD`), in any case. There is no default datum: the API needs one, and a
silent choice would mislabel what a script expected. A product given by number (`-p 3` in
v4) is a usage error.

**USGS.** `--parameter CODE` fetches the site's series of that parameter (`--sublocation`
picks one of its sensors), or `--series ID` one series by its id. `--daily` fetches daily
values instead; with `--parameter` it needs `--statistic` (`mean`, `min`, `max` or a 5-digit
code). A key raises USGS's rate limit: `--api-key-file FILE` (a regular file of at most
4 KiB, on POSIX readable and writable by its owner only: `chmod 600`), else the
environment variable `MOV_USGS_API_KEY`. There is no option that takes the key itself, and no
message prints it.

**NDBC.** The standard meteorological files: every column, or those `--column` names by
their NDBC header names (`WSPD`, `WDIR`, `GST`, `WVHT`, `DPD`, `APD`, `MWD`, `PRES`, `ATMP`,
`WTMP`, `DEWP`, `VIS`, `PTDY`, `TIDE`, in any case). The range picks the real-time file and
the monthly and yearly archive files; a missing file falls back to the next source.

**The other networks** (`kartverket`). `stations show` lists the series that a station offers,
each with its key and the datums that its heights can be put on. `--series` names them by key; without
it the station's first series is fetched. `--datum` takes the vertical datum's name (`MSL`, `NN2000`,
in any case); without it heights are as the network gives them, above chart datum (`CD`) or the
station's own zero (`STND`). The program does the conversion, with the heights that the network
publishes. A zero may have been moved: values of a time for which its height is not known become gaps,
with a `fetch.height_unknown` warning. A series that the station does not offer, or a datum that it
cannot be put on, is a usage error before any request is sent. So is a `--datum` when no series asked for is a
height. Beside a height, a series that is none (a discharge) comes as it is, with a
`fetch.datum_not_applied` warning.

**Running.**

- At most four stations are fetched at once. `--timeout SECONDS` bounds each station's fetch
  (it fails past it).
- **Strict by default.** Any failure fails the run (exit 1) and writes nothing; the target
  is as it was. With `--partial` a failed window or station is a warning: the output holds
  what succeeded and the run exits 4 (exit 1 when nothing succeeded).
- A station with no data in the range is a warning; the run succeeds with the others, and
  exits 3 when no station had data.
- **Memory.** Before any request the run estimates the samples it will hold: the range over
  the finest cadence the request can deliver (CO-OPS: the product's interval, a pair two
  columns and wind three; USGS: one a minute, or one a day; NDBC: one row every 10 minutes
  of 14 columns; the other networks: each series at the network's interval), times the stations. Above `--max-samples` (default 33,554,432, about
  800 MB) the run is a usage error that suggests a shorter range or fewer stations.
- **Progress** (decisions 43 and 82). `--progress[=WHEN]` writes `fetch: 7 of 12 requests`
  to standard error each time the count changes: the requests finished (a failed one
  included) of those known so far, summed over the stations started, so the total grows as
  stations start (at most four run at once). The last line is written before the run ends; a
  station that makes no
  request adds none, and no line follows an interrupt.
  `WHEN` is `always`, `never`, or `auto`, which a bare `--progress` means: lines only when
  standard error is a terminal. `always` forces them for a pipe or a log. Without the option
  there are none. The lines are not diagnostics: `--quiet` and `--diagnostics` do not change
  them, and standard output is byte-identical with and without the option.
- `--dry-run` prints the first requests of each station (`ID URL`, one per line) and sends
  nothing. A USGS fetch shows the series lookup only, since its data requests depend on the
  answer; a request that carries the key shows it as `(redacted)`.

**Units.** Without `--units`, every series keeps the provider's unit (CO-OPS is asked for
metric), and a later station whose unit differs from the first station's is converted to
it. `--units metric|english` converts every series of every station to one unit per kind
of quantity, in every output format, and the unit column (CSV), `unit` (JSON), the header
(IMEDS) and `units` (netCDF) name the converted unit:

| Quantity | `metric` | `english` |
|---|---|---|
| Heights and lengths (water level, prediction, wave height) | m | ft |
| Visibility | m | nmi |
| Speeds (wind, gust, current) | m/s | kt |
| Pressure | hPa | mb |
| Temperatures (air, water, dew point) | °C | °F |
| Discharge | m3/s | ft3/s |
| Conductivity, salinity, humidity, directions, wave periods | as sent | as sent |

English is what NOAA CO-OPS's `units=english` returns, and cubic feet per second; metric is the
units station netCDF stores. The last row has no English unit and is written as the provider
sent it. A series that cannot be converted is `unit_not_converted`: one without a unit, one in a
unit of another kind (a water level in °C, or in a unit text no family knows), or, with
`--daily`, a statistic the conversion does not fit. Every such series gets its own diagnostic.
Without `--partial` they are errors and the run fails (exit 1, nothing written); with
`--partial` they are warnings and the station is left out like a station whose fetch failed
(exit 4 when another station has data, 1 when none has). A daily maximum, minimum, mean, mode or
median converts; a sum or standard deviation converts unless the conversion has an offset (°C to
°F); any other statistic (a variance, say) converts only where the units differ in name alone
(hPa and mb). Station netCDF always stores metric units, so `--units english` with a netCDF
output is a usage error (exit 2). `--dry-run` checks the value (and refuses English with a
netCDF `-o`) and is otherwise unaffected; any other value is a usage error.

**One table.** The stations' series of one run make one table, one column per quantity
(`io::assemble`). A quantity takes the unit and the datum of the first station that has it.
A later station gives `unit_conflict` when its series of that quantity does not convert to
that unit (a series without a unit converts only to a column without one). It gives
`datum_conflict` when its series is against another datum, or when only one of the two has a
datum, since a column names one datum. STND is each station's own zero, so stations all at
STND (USGS gage heights, CO-OPS `--datum stnd`) share a column. A station with two series of
one quantity gives `duplicate_quantity`. Two generic quantities can share a token but differ
in standard name or label; a station whose series does so with an earlier station's gives
`quantity_conflict`. The column keeps the label (netCDF `long_name`) if all its series have
the same one; where they differ it has the quantity's own name. The message names both
stations and both datums or units:

```text
metocean-data: error: station B: its water_level is NAVD88 here and MLLW at station A, and a table names one datum for each quantity
```

Each fails the run, with or without `--partial` (exit 1, nothing written).

Examples:

```sh
metocean-data fetch coops --station 8729840 --product water_level --datum MSL \
    --start 2026-09-01T00:00:00Z --end 2026-10-01T00:00:00Z -o pensacola.nc
metocean-data fetch usgs --bbox -77.5,38.5,-76.5,39.5 --parameter 00060 \
    --start 2026-09-01T00:00:00Z --end 2026-09-02T00:00:00Z -o - --format csv
metocean-data fetch usgs --station USGS-01646500 --parameter 00060 --daily --statistic mean \
    --start 2026-01-01 --end 2026-10-01 -o potomac_daily.json
metocean-data fetch ndbc --near -88,29.5,200 --column WSPD,WDIR,PRES \
    --start 2026-09-01T00:00:00Z --end 2026-09-08T00:00:00Z -o buoy.csv
```

## 4. stations

```
metocean-data stations list  --provider P [SELECTION] [--type T[,T...]] [--format text|csv|json]
                             [--catalog FILE]
metocean-data stations show  --provider P --station ID [--format text|csv|json] [--catalog FILE]
metocean-data stations build --provider P -o FILE|- [--partial] [--timeout SECONDS]
                             [--api-key-file FILE]
metocean-data stations networks
```

- `networks` prints a line for each network: its word (`coops`), and the token that names its catalog
  file and that files carry (`noaa_coops`).
- `list` prints the catalog's stations, all or those of a selection, of any of the given
  types (`--type`; every type of the provider when not given, CO-OPS prediction-only
  stations included):
  text (`ID LAT LON TYPES NAME`), CSV (`id,name,latitude,longitude,types`) or JSON, which is
  a catalog file of those stations (it can be given back as `--catalog`). An empty list is
  exit 3.
- `--type T[,T...]` takes the provider's station types (`docs/gui-design.md` §5.2, decision
  70), exact and lower case: each a type's name (`water_level`) or its token, the network's
  token, a dot and the name (`noaa_coops.water_level`, decision 116). A station is listed
  when it has any of them.

  | Provider | Types (name; token) |
  |---|---|
  | `coops` | `water_level` (an observed water-level series), `met` (a met sensor), `air_gap` (an air-gap sensor), `predictions` (harmonic tide predictions and none of the others: a prediction station without a gauge); tokens `noaa_coops.water_level`, `noaa_coops.met`, `noaa_coops.air_gap`, `noaa_coops.predictions` |
  | `usgs` | `stream` (every site); token `usgs.stream` |
  | `ndbc` | `buoy` (platform `buoy`, `tao`, `dart` or `usv`), `fixed` (any other platform); tokens `ndbc.buoy`, `ndbc.fixed` |
  | `kartverket` | `tide_gauge` (every gauge); token `kartverket.tide_gauge` |

  A type that is unknown, empty, given twice, or another provider's token (`--provider coops
  --type ndbc.buoy`; a bare `buoy` is unknown to coops) is a usage error (exit 2) that names
  the provider's type names. When `--type` rules out every station of a selection, a
  `no_data` warning says so (exit 3).
- The types column lists a station's type tokens in the order of the table, separated by
  commas: `noaa_coops.water_level,noaa_coops.met`.
- In the CSV a cell of text (id, name, types) that begins with `=`, `+`, `-`, `@`, a tab or a
  carriage return has a `'` before it, so that no spreadsheet takes it for a formula. A script
  that reads the CSV gets the `'` too. A cell with a comma, a semicolon, a quote or a line break is
  quoted (RFC 4180), as is a types cell with several. Its rows end in LF, as the tables do, on
  purpose: a pipe's tools read lines. The CSV of data (`fetch`, `convert`, the application's
  exports) ends them in CRLF, on standard output too.
- The JSON has no types: they follow from
  each station's capabilities, and the catalog format has no member for them. No catalog
  that v5 builds has a station of no type (decision 91). A `--catalog` written elsewhere
  may hold one (say, a CO-OPS station whose only offer is high and low tide predictions):
  `list` leaves it out, as it has none of the given types, and `show` prints its types as
  `(none)`.
- `show` prints one station: its name, location and record, its types, and what it offers (CO-OPS:
  the `fetch coops` products it serves at its default datum and the datums it serves, STND only at a
  station with an observed series; USGS: its series; NDBC: owner, program and platform; the other networks: each series with its key, unit, prediction and
  datums).
- `build` fetches the provider's station lists (and, for CO-OPS, every station's
  `datums.json`: the full sweep, where the app's refresh asks only some, decision 89; for `kartverket`,
  every gauge's levels) and
  writes the catalog file (`docs/station-catalog.md`). A request that failed fails the build (exit
  1, nothing written); `--partial` keeps what came (exit 4).

**The snapshots.** The catalogs compiled into the program are
`data/stations/<token>.json.gz`, one for each network (`noaa_coops.json.gz`), gzipped catalog files
(decision 44). To make them again, from a build with the Qt layers and a network connection:

```sh
tools/update_station_snapshot.sh build/dev-qt/src/cli/metocean-data              # every network
tools/update_station_snapshot.sh build/dev-qt/src/cli/metocean-data kartverket   # one
```

The script runs `stations build` for each provider into a temporary file, checks it, compresses
it with `gzip -n -9` (with the same gzip, the same catalog gives the same bytes) and then
replaces the file in `data/stations/`. A failed provider leaves its snapshot as it was, and so
does a build with fewer than half the snapshot's stations unless `--force` is given. For each
provider it prints the old and new station counts, how many ids were added and removed, and the
sizes. The USGS build is one large request (about 22 MB), which a keyless run made in P10; set
`MOV_USGS_API_KEY` if USGS rate-limits it. To review the content, compare `gzip -dc` of the old
and new files.

## 5. Diagnostics

Errors and warnings go to standard error, one line each:

```
metocean-data: error: data/in.imeds: line 7, column 5: not a number: "2.6x"
metocean-data: warning: data/in.imeds: rows out of time order were sorted: U1
```

With `--diagnostics json`, each diagnostic line is a JSON object instead:
`{"severity":"error"|"warning","code","message","subject","count"}`. The lines of `fetch
--progress` (§3; they start with `fetch: `) are not diagnostics and stay plain text.
`code` is a stable token for scripts: `usage.<error>`, `file.<operation>`, `parse.<error>`,
`netcdf.<operation>`, `format.<error>`, `warning.<warning>`, `hwm.<error>`, `fetch.<error>`
(`fetch.no_data`, `fetch.http`, `fetch.deadline_exceeded`, ...), `fetch.<warning>` (`fetch.unit_failed`,
`fetch.retried`, ...), `cancelled`, `no_data`, `out_of_memory` or `internal`. A fetch's message
names the station, and the window or page that failed:
`metocean-data: error: station 8729840: window [2026-09-01T00:00:00Z, 2026-10-01T00:00:00Z): ...`.
`--quiet` drops the warnings; errors always print. Text taken from a file, a path or a
server is printed with `\xNN` for a C0 control, DEL and every byte that is not UTF-8, with
`\u{NNNN}` for a C1 control (U+0080–U+009F) and a bidirectional mark, embedding, override or
isolate (U+061C, U+200E, U+200F, U+202A–U+202E, U+2066–U+2069), and with a backslash
doubled, so a hostile file cannot drive or disguise the terminal or forge an escape.

## 6. Exit codes

| Outcome (first matching row) | Exit |
|---|---|
| usage error | 2 |
| interrupted, nothing written | 130 |
| failure | 1 |
| partial result | 4 |
| no data | 3 |
| success | 0 |

## 7. Output, broken pipes and interrupts

- **Strict output.** A file is written atomically and streamed as it is made, so the
  output text is never held whole: after any failure the target is as it was and no
  temporary file remains. Standard output is buffered whole and written once,
  only when the run succeeds.
- **Broken pipe.** A reader that leaves early (`metocean-data ... | head`) is not a failure:
  the run ends quietly with the code it would have had, on every platform. Any other error
  writing standard output is a failure (exit 1).
- **Interrupt.** The first Ctrl-C (SIGINT; on Windows also Ctrl-Break) asks the run to stop.
  A network command cancels its requests at once (the handler wakes the event loop);
  reading stops at its next check; writing checks between its chunks (64 KiB of text, or
  one netCDF data variable) and once more just before it replaces the target, and then
  leaves the target as it was. The file being in place is the decision point: exit 130
  always means the target is untouched, and a run whose output was committed before the
  interrupt took effect ends as a success (0). A program started in the background with
  Ctrl-C ignored keeps ignoring it.
- **Second interrupt.** A second Ctrl-C ends the process at once with 130. A write in
  progress then leaves its temporary file, `.mov-<16 hex digits>.tmp` beside the target;
  the target itself is still either the old file or none.

## 8. For contributors

The design is `docs/providers-design.md` §9; its Appendix B (§9.5, §9.6) lists where the build
differs from it. `tides` and `harmonics` (`docs/harmonics-engine.md` §7.8) join this command
line later.

| File | |
|---|---|
| `src/cli/include/mov/cli/command.hpp` | `Command`: the typed command line. The output type cannot hold netCDF to standard output; `ClassBreaks` keeps the breaks as given. |
| `src/cli/include/mov/cli/to_command.hpp` | `to_command(args) -> expected<Command, UsageError>`: pure and Qt-free. The command table (`CommandSpec`) holds each command's options and its builder. |
| `src/cli/include/mov/cli/outcome.hpp` | `StationOutcome`, `RunOutcome` (a chain whose join is the later outcome), `exit_code` and `commits_output`, exhaustive switches. |
| `src/cli/include/mov/cli/describe.hpp` | `Diagnostic`, `describe(...)`, `printable` (fetch's). The sentences of io and fetch errors and warnings are fetch's (`mov/fetch/describe.hpp`, shared with the app); the CLI adds each one's stable token, the file it is about, and the text of core's and its own errors (`docs/core-design.md` §2.12). Variants are visited, and every enumerator has a token row checked against its enumerator order at compile time. |
| `src/cli/include/mov/cli/run.hpp` | `Services` (standard streams, interrupt flag, clock), `Reporter`, `render`, `run(args, services) -> int`. |
| `src/cli/include/mov/cli/terminal.hpp` | The interrupt handler and the standard streams (POSIX and Windows). |
| `src/cli/convert_command.cpp` | `convert`: the table of which input takes which option (`option_rules`), the validated inputs of each reader, the commit. |
| `src/cli/hwm_stats_command.cpp` | `hwm-stats`. |
| `src/cli/include/mov/cli/network_command.hpp` | The typed `fetch` and `stations` commands: selections, `CoopsChoice` (a product, and the wind component), the USGS queries, the run options. |
| `src/cli/network_args.cpp`, `args.cpp` | Their option tables and builders, and the scanner shared by every command. |
| `src/cli/include/mov/cli/coops_products.hpp` | The CO-OPS `(product, interval) -> Product` rule table and the datum names. |
| `src/cli/include/mov/cli/selection.hpp` | Stations files, `select_stations` against a catalog and the offer checks (`core::offered`). |
| `src/cli/include/mov/cli/fetch_plan.hpp` | Each station's request and the memory estimate. |
| `src/cli/include/mov/cli/series_output.hpp` | The output of `convert` and `fetch`: `write_series`, `format_series`. A fetch's stations become one table through io's `in_system` (`--units`) and `assemble` (`src/io/include/mov/io/series_table.hpp`, shared with the app's export); `describe` words `assemble`'s errors. |
| `src/cli/include/mov/cli/station_list.hpp`, `key_file.hpp`, `fetched.hpp` | `stations list/show` text, the key file, a fetch's value as columns. |
| `src/cli/qt/` | The Qt edge (`mov_cli_qt`, built with the Qt layers): `NetworkRunner` and its sessions (`fetch_session.cpp`, `stations_session.cpp`), `InterruptWake`, `RecordingTransport`. |
| `src/cli/main.cpp` | Hands argv, the terminal and the clock to `run`; with the Qt layers it makes the `QCoreApplication`, the runner and the wake-up, and runs every command from its event loop (one `exec()`). |

Tests (`tests/cli/`):

- `to_command` table tests.
- The outcome laws, checked with `STATIC_REQUIRE`.
- Every phrase and token, distinct, for every enumerator (`detail::count<E>()`).
- `convert` and `hwm-stats` run in-process against io's own readers and writers and
  `golden.py`'s statistics, including an interrupt at every poll in turn (exit 0 with the
  whole file, or 130 with none).
- The terminal: EPIPE, SIGINT and an ignored SIGINT in a forked child, on POSIX.
- The binary end to end through `run_cli.cmake`, with goldens in `tests/fixtures/cli/`, a
  non-ASCII path, and a broken-pipe test (`epipe.sh` on POSIX, `windows_pipe_reader.cpp` on
  Windows).
- The libFuzzer target `fuzz_to_command`.
- `fetch` and `stations` command lines (`test_network_args.cpp`) and their pure parts
  (`test_network_pure.cpp`): the rule table, selections, the memory estimate, the table a
  fetch writes, station lists, the key file.
- `--units` (`test_units.cpp`): the unit each text format and station netCDF names after
  the conversion, an IMEDS round trip, and the refusals' messages. The conversion and the
  table themselves are io's tests (`tests/io/test_series_table.cpp`).
- `tests/cli/qt/` (label `qt`): the commands in-process over the providers' `FakeTransport`
  and cassettes: outputs, strict and `--partial` failures, dry runs, an interrupt, `stations
  build`, and `--record-cassette`.

**Recording a cassette.** `--record-cassette DIR` (not in `--help`) keeps every exchange of
a `fetch` or `stations build` and writes `DIR/exchanges.json` and `DIR/bodyN-<hash>.json|txt` in
the format `tests/support/providers/cassette.cpp` replays; `DIR` belongs in
`tests/fixtures/providers/cassettes/` and its name must be `[a-z0-9_]+`. It refuses to run
with a key (`--api-key-file` or `MOV_USGS_API_KEY`) or with `--dry-run`, never sends a
request that carries a key or is not https, and checks the saved text for `api_key` in any
spelling, as `tools/record_cassette.py` does. Nothing is saved after an interrupt, a usage
error or a run that made no exchange; a new recording removes the old `bodyN` files.
Describe the recording in the cassettes' `provenance.txt`.
