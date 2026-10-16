# metocean-data

`metocean-data` is MetOceanViewer's command-line tool. It is driven entirely by flags and never
prompts. This page describes the commands that need no network: `convert` (from P9a) and
`hwm-stats` (which replaces MetOceanHWMStats). `fetch` and `stations` (P9b) and `tides` and
`harmonics` (H8) are designed in `docs/providers-design.md` §9 and `docs/harmonics-engine.md`
§7.8. §9.5 of the providers design lists where this build differs from the design.

```
metocean-data --help | --version
metocean-data convert IN -o OUT|- [--format netcdf|imeds|csv|json] [input options]
metocean-data hwm-stats FILE --units ft|m [--through-origin] [--breaks B1,...,B7]
                             [--format text|json]
every command: [--diagnostics text|json] [--quiet] [-h|--help]
```

Options take `--name value` or `--name=value`; `-o` and `-h` are the short spellings. An
option may be given once. A value is the next argument even when it starts with a dash
(`--breaks -5,...`). Otherwise an argument that starts with a dash is an option, except a
lone `-` and anything after `--`. `--help` after a command shows that command's help,
whatever else is on the line.

## 1. convert

`convert` reads one station series file, of whatever kind, and writes its stations in the
format asked for. The input's kind comes from its content (`io::detect_file`), never from
its name.

| Input | Reader |
|---|---|
| Station netCDF: v5, foreign CF DSG `timeSeries`, legacy v4 | `read_station_netcdf` |
| ADCIRC netCDF station output (`fort.61.nc` ...) | `read_adcirc_netcdf` |
| ADCIRC ASCII station output (`fort.61`, `62`, `71`, `72`) | `read_adcirc_ascii` |
| D-Flow FM history file (`_his.nc`) | `read_dflow` |
| IMEDS | `read_imeds` |

A high-water-mark file is a usage error that points to `hwm-stats`. Any other file is a
failure (exit 1): text no reader recognizes, a netCDF file of another convention, or another
MetOceanViewer format.

**Output.** `-o OUT` names the file, and `-o -` names standard output. The format is
`--format`, or else it comes from the extension of `OUT`: `.nc` (station netCDF,
`docs/station-netcdf.md`), `.imeds`, `.csv` (decision 27's long format) or `.json`
(`docs/series-json.md`). When both are given and disagree, or neither names a format, it is
a usage error. Standard output takes the text formats only. IMEDS holds one quantity, so
a table with several columns (ADCIRC velocity or wind) fails there (exit 1); write it as
netCDF, CSV or JSON instead.

**Input options.** Each option applies to some kinds of input. Given for any other kind, it
is a usage error (exit 2) and is never ignored. A required option that is missing is a usage
error too. All of this is checked after the input is detected and before anything is read.

| Option | Station netCDF | ADCIRC netCDF | ADCIRC ASCII | D-Flow FM | IMEDS |
|---|---|---|---|---|---|
| `--stations all\|I,J,...` (0-based indices, distinct, in that order; default all) | optional | optional | optional | optional | refused |
| `--crs EPSG:N` (the CRS of the station coordinates; the files do not say) | refused | required | required | required | refused |
| `--cold-start T` (ISO 8601 UTC) | refused | optional (replaces the epoch of `time:units`) | required | refused | refused |
| `--station-file F` | refused | refused | required | refused | refused |
| `--kind elevation\|velocity\|pressure\|wind` | refused | optional (default: the first the file has) | required | refused | refused |
| `--variable NAME` (a variable of the file, or a derived one: `wind_speed`, `2D_current_speed`, ...) | refused | refused | refused | required | refused |
| `--layer N` (from 1) | refused | refused | refused | required for a layered variable, refused for a flat one | refused |

The usage errors that only the input can reveal: a station index past the last station (the
message gives the station count), a `--kind` whose column count is not the file's, a D-Flow
variable the file does not have (the message lists the ones it has), and a layer out of
range. Times are `core::parse_utc_datetime` forms. v4's `yyyyMMddhhmmss`, which v4 read as
local time, is refused with a hint.

**Data.** An input without a single sample has no data: exit 3, a `no_data` warning, and
nothing written.

```sh
metocean-data convert fort.61 --station-file stations.txt --kind elevation \
    --crs EPSG:4326 --cold-start 2026-09-01T00:00:00Z -o run.nc
metocean-data convert his.nc --variable waterlevel --crs EPSG:4326 --stations 0,4 -o - --format csv
metocean-data convert observed.imeds -o observed.json
```

## 2. hwm-stats

`hwm-stats` computes the statistics of a model against surveyed high-water marks
(`core::hwm_stats`; `docs/core-design.md` §3). `FILE` has one mark per line: `lon, lat,
ground, observed, modeled[, difference]` (`io::read_hwm_csv`). A modeled value at or below
-999 counts as dry and is left out.

| Option | |
|---|---|
| `--units ft\|m` | Required: the unit of the file's elevations. The file does not say, and the lengths of the report, the default class breaks and the elevation bound (1e4 m) depend on it. As with `--datum` (§9.1 of the providers design), a silent default would mislabel the results. |
| `--through-origin` | Fit `modeled = slope · observed`. The default fit has an intercept. |
| `--breaks B1,...,B7` | The seven error class breaks, in `--units`, increasing. Default: -5, -3.5, -1.5, 0, 1.5, 3.5, 5 ft or -1.5, -1, -0.5, 0, 0.5, 1, 1.5 m. |
| `--format text\|json` | The report's format (default: text). |

The text report keeps MetOceanHWMStats's lines and adds the mean error and the error classes:

```
Processed 8 high water marks. [Ignored 2 dry locations]
Regression Line Slope:     1.214286
Regression Line Intercept: -0.333333 m
Correlation (R2):          0.875935
Mean Error:                0.416667 m
Standard Deviation:        0.944281 m

Error Classes (modeled - observed, m):
  [-inf, -1.5)            0
  ...
  [1.5, inf)              1
  dry                     2
```

Through the origin, the intercept line reads `0 (through the origin)`. A value that does not
exist is `n/a`: R² with no degrees of freedom left, or the standard deviation of a single
wet mark. An error on a break counts in the class above it (`core::classify`).

The JSON report is one object, `{"format":"metoceanviewer-hwm-stats","version":"1.0",
"unit","marks","wet","dry","fit":"free"|"through_origin","slope","intercept","r_squared",
"mean_error","error_stddev","classes":{"breaks":[7],"counts":[8],"dry"}}`. Lengths are in
`unit`. `intercept` is `null` through the origin. `r_squared` and `error_stddev` are `null`
where the text says `n/a`. Numbers are the shortest text that reads back as the same double;
the breaks have six significant digits.

**Differences from MetOceanHWMStats.** The standard deviation divides by n − 1 (decision
17); v4 divided by n. Through the origin, R² is the uncentred `1 − SSres/Σy²` (decision 25),
where v4 centred the denominator. `-f FILE` and `-z` become the argument and
`--through-origin`; the old spellings are usage errors that name the new ones. v4 never
said what unit its numbers were in.

**Outcome.** When every mark is dry the outcome is no data: exit 3, with nothing on
standard output. A fit with an intercept needs 2 wet marks. With fewer, or when every
observed value is the same, the run fails (exit 1) and the message says why.

## 3. Diagnostics

Errors and warnings go to standard error, one line each:

```
metocean-data: error: data/in.imeds: line 7, column 5: not a number: "2.6x"
metocean-data: warning: data/in.imeds: rows out of time order were sorted: U1
```

With `--diagnostics json`, each line is a JSON object instead:
`{"severity":"error"|"warning","code","message","subject","count"}`. `code` is a stable token
for scripts: `usage.<UsageErrc>`, `file.<FileOp>`, `parse.<ParseErrc>`, `netcdf.<NcOp>`,
`format.<FormatErrc>`, `warning.<WarningCode>`, `hwm.<error>`, `cancelled` or `no_data`.
`--quiet` drops the warnings; errors always print. Text taken from a file or a path is
printed with `\xNN` for every byte that is not printable UTF-8, so a hostile file cannot
drive the terminal.

All of the text comes from one place, `src/cli/describe.cpp`. It visits every error variant
of core and io that the commands can return. Every enumerator has a row in a table, and a
compile-time check keeps the rows in enumerator order. core and io hold no text
(`docs/core-design.md` §2.12).

## 4. Exit codes

| Run outcome (first matching row) | Exit |
|---|---|
| usage error | 2 |
| interrupted | 130 |
| a unit of work failed | 1 |
| partial result (`--partial`, P9b) | 4 |
| no data: every unit has none, or there was no unit | 3 |
| otherwise | 0 |

`mov/cli/outcome.hpp` defines the order as a join: `RunOutcome` is a chain, the join of two
outcomes is the later one, and `exit_code` is a switch with no default. A convert is one
unit of work; a fetch (P9b) has one per station.

## 5. Output, broken pipes and interrupts

- **Strict output.** A file is written atomically (`io::write_file_atomic`,
  `io::write_station_netcdf`): after any failure the target is as it was and no temporary file
  remains. Standard output is buffered whole and written once, only when the run succeeds.
- **Broken pipe.** SIGPIPE is ignored. A write to standard output that fails with EPIPE
  (`metocean-data ... | head`) ends the run quietly, with the code it would have had. Any
  other write error is a failure (exit 1).
- **Interrupt.** The first SIGINT (Windows: Ctrl-C or Ctrl-Break, through a console control
  handler) only sets a flag. The readers poll it through their `StopToken` and stop with
  `Cancelled`. A text output checks it again just before its atomic commit and abandons the
  file. A station netCDF write checks it before it starts and then runs to the end, because
  the io writer takes no stop token. The run then ends with 130 because the flag is set,
  whatever the command returned. A second SIGINT ends the process at once with
  `_exit(130)`.

## 6. Code

| File | |
|---|---|
| `src/cli/include/mov/cli/command.hpp` | `Command`: the typed command line. The output type cannot hold netCDF to standard output. |
| `src/cli/include/mov/cli/to_command.hpp` | `to_command(args) -> expected<Command, UsageError>`: pure and Qt-free. |
| `src/cli/include/mov/cli/outcome.hpp` | `StationOutcome`, `RunOutcome`, `join`, `exit_code`, `commits_output` (constexpr). |
| `src/cli/include/mov/cli/describe.hpp` | `Diagnostic`, `describe(...)`, `printable`. |
| `src/cli/include/mov/cli/run.hpp` | `Services` (standard streams, interrupt flag, clock), `Reporter`, `render`, `run(args, services) -> int`. |
| `src/cli/include/mov/cli/terminal.hpp` | The interrupt handler and the standard streams (POSIX and Windows). |
| `src/cli/convert_command.cpp`, `hwm_stats_command.cpp` | The commands. |
| `src/cli/main.cpp` | Hands argv, the terminal and the clock to `run`. |

Tests (`tests/cli/`):

- `to_command` table tests.
- The outcome laws, checked with `STATIC_REQUIRE`.
- Every phrase and token, distinct.
- `convert` and `hwm-stats` run in-process against io's own readers and writers and
  `golden.py`'s statistics.
- The terminal: EPIPE and SIGINT in a forked child, on POSIX.
- The binary end to end through `run_cli.cmake`, with goldens in `tests/fixtures/cli/`, plus
  a `| head` test for the broken pipe.
- The libFuzzer target `fuzz_to_command`.
