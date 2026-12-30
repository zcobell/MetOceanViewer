# Station files of ADCIRC, Cocoa and ADCIRCModules

This page says what the three programs write, taken from their sources, and what the v5
readers do with it. `docs/legacy-formats.md` describes v4's readers. This page corrects it
where v4, and so our first readers, had only a few files of their own to go by.

Sources, read in December 2026. `file:line` is of these versions:

| Program | Version | Short name below |
|---|---|---|
| ADCIRC | v56.2.0-beta, commit 09a35bb1 | AD |
| ADCIRC of NOAA's STOFS | commit b2a6868 (2023) | the same unless stated |
| Cocoa | 0.9.0, commit 83d4376f | CO |
| ADCIRCModules | v0.5.0-beta, commit a5eebe96 | AM |

ADCIRC 51.52 is known only from v4's fixtures.

## 1. ADCIRC: which file has which form

The sign and size of NOUTE (61), NOUTV (62), NOUTM (71, 72, 91), NOUTC (81) in the
`fort.15` choose the form (AD `src/read_input.F:3627-3655`):

| Value | Form | v5 |
|---|---|---|
| 1 | ASCII | read (§3) |
| 2 | binary; "no longer supported", the run stops | not read |
| 3 | netCDF classic | read (§2) |
| 5 | netCDF-4, classic model, deflate and shuffle | read (§2) |
| 4, 6 and up | invalid for stations (4 is sparse ASCII, for the mesh-wide files only) | — |
| negative | the same form; a hot start replaces the file and does not add to it | — |

| File | netCDF variable | ASCII columns | Kind in v5 |
|---|---|---|---|
| `fort.61` water level | `zeta` | 1 | `elevation` |
| `fort.62` velocity | `u-vel`, `v-vel` | 2 | `velocity` |
| `fort.71` pressure | `pressure` | 1 | `pressure` |
| `fort.72` wind, or wind stress (§2.4) | `windx`, `windy` | 2 | `wind` |
| `fort.91` ice concentration | `iceaf` | 1 | `ice` |
| `dynamicWaterlevelCorrection.61` | `dynamicWaterlevelCorrection` | 1 | `water-level-correction` |
| `fort.41`, `42`, `43` 3D stations | `sigmat`, `salinity`, `temperature`; `u-vel3D`, `v-vel3D`, `w-vel3D`; `q20`, `l`, `ev`: (time, `num_v_nodes`, station) | per layer | not read |
| `fort.51`, `52` harmonic constituents | `amp`, `phs`; `u-vel-amp`, ... | per constituent | not read |
| `fort.75` bathymetry, `fort.81` concentration | none | 1 | not read |

A netCDF file of a kind that v5 does not read gives the error `missing_variable: zeta`. The
ASCII files do not name what they hold; `--kind` says it. So a `fort.75` or `fort.81` would
read as any kind with one column.

## 2. ADCIRC netCDF

`initStationFile`, AD `src/netcdfio.F90:563-1454`. In a parallel run adcprep creates the
file (`createNetCDFOutputFile`, `:3843`), so a run that stopped early leaves a file with no
time steps. That reads as an empty table, not an error.

### 2.1 Layout

| | |
|---|---|
| Dimensions | `time` (unlimited), `station`, `namelen` = 50 (AD `src/global.F:651`) |
| `time(time)` | double, seconds since the cold start |
| `station_name(station, namelen)` | char, padded with blanks |
| `x(station)`, `y(station)` | double; degrees, or meters or feet when ICS is 1 |
| data `(time, station)` | double, `_FillValue` = -99999.0; `dry_Value` = -99999.0 on some |
| `model` | global, "ADCIRC": how a file is recognized |
| `ics`, `nws` | global int, after the options packed into them were taken off; `ics` as its magnitude, `nws` with its sign |
| `slam0`, `sfea0` | global double, degrees: the center of the projection |

51.52 wrote `x` and `y` as float. Dry is -99999 in `zeta` and in the velocities; the readers
take any value at or below -999 as dry.

### 2.2 The cold start

In a `fort.15` with netCDF output, the last metadata line is NCDATE. ADCIRC reads the
**whole line**, 80 characters (AD `src/read_input.F:4804`, `src/control.F:604`,
`prep/read_global.F:2056`), and writes (`defineTimeAttributes`, `src/netcdfio.F90:10051`):

- `time:units` = `"seconds since "` followed by the line, the whole cut at 60 characters;
- `time:base_date` = the line.

There is no `calendar`. Only a build with `DATETIME` checks the line, against
`%Y-%m-%d %H:%M:%S` (`src/read_input.F:4808`); the manual asks for
`yyyy-MM-dd hh:mm:ss tz`. The function that would cut a comment (`metalength`, `:10310`) is
not called for this line. The input files of the test suite have:

```
2020-04-28 00:00:00
2011-08-21 00:00:00 UTC
2018-01-01 00:00
2020-04-28 00:00:00 -00:00 ! NCDASE - BASE_DATE
```

The reader has to choose between the two attributes. It takes the date from `base_date` when
`units` has no date, or when `units` is just what the cut left of that line (the cut can
lose a time zone). Any other `units`, a shorter one included, was changed after the run. It
stands, because every other program reads that attribute. An exclamation mark and what
follows it are ignored; the rest must be a CF date. A text that is no date ("seconds since
Met", v4's fixtures) is `cold_start_required`. The reader always reports the epoch it used
(`epoch_used`), because a wrong date in a `fort.15` does not disturb a run without tides,
and so can go unnoticed.

After a hot start `time` still counts from the cold start (AD `src/timestep.F:257`). The run
continues the file at the matching time (`:5151`), so times do not repeat.

### 2.3 Exchanged coordinates

**In a serial run in longitude and latitude, `x` holds the latitudes and `y` the
longitudes.** Their attributes say the opposite. This is a defect of ADCIRC, in every
version read: `readStations` (AD `src/read_input.F:5960`) takes `..., lat, lon, ...` and
is called with `..., SLEL, SFEL, ...`, longitudes first (`:3735`, `:3858`, `:3987`,
`:4117`, `:5359`, `:5404`, `:5447`); the output then writes `SLEL` as `x`
(`src/write_output.F:531`). The interpolation uses other arrays, so the values are
right. adcprep has a reader of its own, so the files of parallel runs are right. The
same case of ADCIRC's test suite, run both ways, shows it: (40.99, -72.06) serial,
(-72.06, 40.99) parallel.

Nothing in the file says which way round it is. When the caller's CRS is geographic and the
file does not say it is Cartesian, the reader decides from the values
(`src/io/adcirc_run.hpp`). It looks at the stations that have two finite coordinates within
360°:

1. an `x` outside -86° to 90° is a longitude (nothing south of that is sea): as written;
2. a `y` outside those limits is a longitude too: exchanged, and put right
   (`station_axes_exchanged`);
3. else the center of the projection, (`slam0`, `sfea0`), decides, if the middle of the
   stations is near it one way round and more than 45° from it the other way round. The
   positions are read as written, or as exchanged with the warning
   `station_axes_judged_exchanged`. Near is 20° for ICS 2, whose center is by convention a
   point in the mesh, and 5° for 20 to 24, whose center may be anywhere;
4. else the file does not tell: as written, with the warning `station_axes_uncertain`.

Rules 1 and 2 cover the Gulf of Mexico west of 86° W, rule 3 the rest of most regional meshes.
Rule 4 is what remains: a file without `ics`, without a center or with (0, 0), and a region whose longitudes
and latitudes are alike (the Levant, the Red Sea, the Gulf of Guinea). The center (0, 45)
counts as none. The global cases of the test suite have it with ICS -22, a rotated pole,
where the center is in rotated coordinates. ADCIRC writes only the magnitude of ICS
(`src/read_input.F:1111`), so the file does not say that the pole is rotated.

Rule 3 is a judgment. A global or rotated run with an unusual center can deceive it, and
when it reads the file as written it gives no warning. The caller can overrule every rule
(`AxisOrder`; `--station-axes` of `metocean-data convert`), and is then not warned.

### 2.4 Units and attributes

`putUnitsAttribute` (`:10444`) writes feet when G is 11 or more, which ADCIRC allows only
with ICS 1 (`src/read_input.F:2481`).

| Variable | metric | English | v5 |
|---|---|---|---|
| `zeta`, `dynamicWaterlevelCorrection` | `m` | `ft` | m, ft |
| `u-vel`, `v-vel` | `m s-1` | `ft s-1` | m s-1, ft s-1 |
| `pressure` | `meters of water` | the same, wrongly | meters of water |
| `windx`, `windy`, 2 < NWS < 100 | `m s-1` | `ft s-1`, wrongly | m s-1; but NWS 7: stress |
| `windx`, other NWS (`windy` has none, `:1290`) | `m2 s-2` | `ft s-2` | stress: m2 s-2, ft2 s-2 |
| `iceaf` | `unitless` | the same | 1 |

- With NWS 1, 2 and 7 the forcing file holds a wind **stress** over the density of water,
  and `fort.72` repeats it (AD `src/wind.F:905-950`). The columns are then
  `wind_stress_x`, `wind_stress_y`. NWS 7 is labeled `m s-1` all the same. NWS decides,
  the units only when it is absent.
- **A wind speed is in m s-1 whatever G is**, and the label of a run in feet is wrong. No
  NWS converts to feet: NWS 4 makes m/s of knots (`src/wind.F:3409`), and the others are
  declared in m/s (`:881`). NWS 3, 5 and 6 (`:3278`, `:1052`, `:3496`) repeat the numbers of
  the forcing file without a look at G; those must be m/s as well, because the drag law
  they go into, 0.001 (0.75 + 0.067 W), is Garratt's in m/s (`:520`). The reader keeps
  m s-1 and says so (`wind_unit_ignored`).
- **The pressure of a run in feet is wrong, and the file does not show it.** ADCIRC divides
  pascals by 1000 G with G in ft/s² (`src/wind.F:353`), so 1013 hPa is written as 3.15
  "meters of water" where a metric run has 10.33. `fort.71.nc` has neither G nor feet in it:
  the reader trusts the label, and the pressure comes out 3.28 times too small. An ASCII file has no
  label, but its user says the units of the run (`AdcircAsciiRequest::units`): the reader then puts
  the pressure right.
- 51.52 writes `m s-2` for the velocities and the wind. From this text the readers take only
  whether the units are metric or English.
- A text that is none of these gives the warning `unrecognized_unit` and is read as metric.

`ics`: 1 Cartesian; 2 and 20 to 24 longitude and latitude (`src/read_input.F:1109-1139`),
a rotated pole (negative) written as its magnitude. When the caller's CRS is of the other
sort, the reader gives the warning `crs_mismatch`.

**Speed and direction.** `windx`, `windy` are where the wind blows to: ADCIRC makes them of a
speed and a direction as -W sin(dir), -W cos(dir) (AD `src/wind.F:3320`). v5 computes both
back (`mov/core/vector_columns.hpp`). Of a velocity it computes the speed only, because of the
next paragraph.

**Velocities on a rotated pole** (negative ICS) are along the rotated axes in files written
before July 2026, those of the STOFS version included: `fort.62` interpolates `UU2`, `VV2` as they
are computed. Since AD commit bdc53165 they are turned to east and north for the output
(`updateGeographicOutputVelocity`, `src/write_output.F:1809`). The wind is east and north in
both. As the file does not say that the pole is rotated (§2.3), the reader takes them as
east and north: the speed is right, and a direction would be off by the angle between the two
frames, with nothing to show it.

## 3. ADCIRC ASCII

`src/globalio.F:963-1222`:

```
line 1    1X,A32, 2X,A24, 2X,A24                run description, run id, mesh name
line 2    NSETS  NSTATIONS  DT*NSPOOL  NSPOOL  NCOLS  FileFmtVersion: n
record    2X,1PE20.10E3, 5X,I10                 seconds since the cold start, step
station   2X,I8, 2X,1PE20.10E3 [, 2X,1PE20.10E3]
```

- Every station has a line in every record; there is no sparse form for stations.
- Older versions end line 2 after NCOLS. The version number is not needed.
- Dry is -99999, as in the netCDF file.
- `fort.41` to `fort.43` have another header (six numbers, no `FileFmtVersion`; AD
  `src/write_output.F:2846-2965`), the sigma levels in each record, and each station
  repeated per layer.
- The file states neither positions, nor the cold start, nor units, nor ICS or NWS: a run
  in feet, and a wind stress, read as meters and a wind speed.

### 3.1 Station lists

The station lines are in the `fort.15` or in a file beside it: `elev_stat.151`,
`vel_stat.151`, `met_stat.151`, `conc_stat.151`. A first line has the count, then
`x y name`. ADCIRC (`src/read_input.F:3695`, `:5960`; `parse`, `src/global.F:1353`):

- takes the magnitude of the count (it is negative in a `fort.15` whose stations are in
  the other file) and ignores the rest of its line;
- reads that many lines and ignores any after them: `extra_station_lines` counts them;
- separates the two coordinates at a blank, tab or comma; they may have a `D` exponent;
- takes the rest as the name, commas included, with each run of blanks made one. It drops an
  exclamation mark that begins the name, and ends the name at the next one;
- reads 132 characters of a line and keeps 50 of the name (v5 keeps all).

```
3   ! TOTAL NUMBER OF ELEVATION RECORDING STATIONS
80668.4 12256.0     ! COORD. OF ELEVATION STATION
-94.985000 29.681700 Morgans Point, Barbours Cut ID:8770613
```

The names here are "COORD. OF ELEVATION STATION" and "Morgans Point, Barbours Cut
ID:8770613", as they are in the netCDF file.

## 4. ADCIRCModules

GPL-3; the successor of the library in v4.

| Format | What differs from v4's | Where |
|---|---|---|
| IMEDS | Line 3 is `% ADCIRCModules UTC <datum> <unit>`: the percent sign is not the source. The null prints as `-1.797693e+308`, which is a finite number: read as Missing | AM `src/Hmdf.cpp:292-323` |
| IMEDS | Names have `_` for blanks and commas; rows have seconds | the same |
| Station netCDF | Past 9999 stations the numbers in the names have seven digits (`time_station_0000001`) | `src/Hmdf.cpp:342-352` |
| High-water marks | Seven columns and no header: `x, y, 0.0, observed, modeled, difference, distance`. A row of seven is read only when the sixth is modeled less observed, to the six decimals printed: with an id in front, seven numbers would read shifted. Dry is -99999 times the unit factor, still below -999 | `utilities/highWaterMarks/main.cpp`, `writeCsv` |

The statistics of `highWaterMarks` use v4's formulas: R² through zero as ours, but a standard
deviation that divides by n, where ours divides by n − 1 (decision 17). It takes a modeled value above -900 as wet, and we take one above -999; no
value lies between.

## 5. Cocoa

`src/cocoa_kernel/io/output/StationFile.cpp:40-420`, `OutputVariableRegistry.cpp`. One
netCDF-4 file with every variable asked for; it is CF, not ADCIRC's layout, and is read
as a foreign CF file (`docs/station-netcdf.md` §12), without a CRS or a cold start to
state.

| | ADCIRC | Cocoa |
|---|---|---|
| Recognized by | `model` = "ADCIRC" | `Conventions` = "CF-1.8", `featureType` = "timeSeries" |
| `time:units` | seconds since NCDATE | `seconds since 1970-01-01 00:00:00`, `calendar` "standard" |
| Positions | `x`, `y`, often exchanged | `lon`, `lat` (WGS 84, variable `crs`), `depth` |
| Names | 50 characters, blanks | the longest name, NULs; `cf_role` "timeseries_id" |
| Data | double | float, chunked, deflated |
| -99999 | dry (water level) | dry **or outside the mesh**: Missing |
| Files | one per output | one |

| Variables | Unit | In v5 |
|---|---|---|
| `zeta` (`sea_surface_height_above_geoid`) | m | `water_level` |
| `ucx`, `ucy` | m s-1 | `current_u`, `current_v` |
| `pressure` (`air_pressure_at_mean_sea_level`) | **Pa** | `air_pressure` |
| `wind_u`, `wind_v` | m s-1 | `wind_u`, `wind_v` |
| `wave_hs`, `wave_tps` | m, s | `wave_height`, `wave_period_dominant` |
| `wave_dir`, `wave_tm01`, `wave_tmm10` | degrees, s, s | by their own names |
| `ice_concentration`, `water_level_correction`, `tide_potential` | 1, m, m | by their own names |
| `bpg_effective_x/y`, `wave_force_x/y` | m s-2, m2 s-2 | by their own names |

Cocoa's standard names for water level and pressure are narrower than the registry's. The
reader takes them for the registry's quantities only when no other variable of the file has
the registry's own name. No datum is assumed for "above geoid". The station's one name
becomes its id.

No station file that Cocoa wrote was at hand: the test writes one with netCDF-C in this
layout (`tests/io/test_station_netcdf_cocoa.cpp`).

## 6. What the first readers assumed

| Assumption | |
|---|---|
| Dimension and variable names, `model` = "ADCIRC" | holds |
| Seconds, double; the date forms `yyyy-mm-dd hh:mm[:ss]` with or without `UTC` or `±hh:mm` | holds |
| -99999 is fill and dry | holds |
| ASCII header, records, numbers; records past a hot start | holds |
| No time steps yet | holds |
| `time:units` ends with the date | **no**: a comment may follow (§2.2) |
| `x` is the longitude | **no**, in serial runs (§2.3) |
| `ics` is 1 or 2 | **no**: 20 to 24 (§2.4) |
| Metric units | **no** (§2.4), but the wind is |
| `fort.72` is a wind speed | **no**, with NWS 1, 2 and 7 (§2.4) |
| Commas in a station line only separate; the count is positive and exact | **no** (§3.1) |
| High-water-mark files have five or six columns | **no**: seven (§4) |

The readers were run over 71 station files of ADCIRC's test cases and compared with an
independent reading of the values, times and positions. Nine files of those cases are in
this repository (`tests/fixtures/io/adcirc_real/`). They cover every kind but ice, `x` and
`y` both ways round, and both netCDF and ASCII. None is an ICS 22 run. The other tests write
synthetic files in the same layout (`tests/io/support/model_fixtures.cpp`).
