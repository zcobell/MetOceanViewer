# metocean-data

`metocean-data` is MetOceanViewer's command-line tool. It is driven entirely by flags and never
prompts. This page covers its two commands that work on local files: `convert` and
`hwm-stats` (which replaces MetOceanHWMStats).

```
metocean-data --help | --version
metocean-data convert IN -o OUT|- [--format netcdf|imeds|csv|json] [input options]
metocean-data hwm-stats FILE --units ft|m [--through-origin] [--breaks B1,...,B7]
                             [--format text|json]
every command: [--diagnostics text|json] [--quiet] [-h|--help]
```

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
| ADCIRC ASCII station output (`fort.61`, `62`, `71`, `72`) |
| D-Flow FM history file (`_his.nc`) |
| IMEDS |

A high-water-mark file is a usage error that points to `hwm-stats`. Any other file is a
failure (exit 1): text that is none of these, a netCDF file of another convention, or
another MetOceanViewer format.

**Output.** `-o OUT` names the file, and `-o -` names standard output. The format is
`--format`, or else it comes from the extension of `OUT`: `.nc` (station netCDF,
`docs/station-netcdf.md`), `.imeds`, `.csv` (one row per sample) or `.json`
(`docs/series-json.md`). When both are given and disagree, or neither names a format, it is
a usage error. Standard output takes the text formats only. IMEDS holds one quantity, so
a file with several (ADCIRC velocity or wind) fails there (exit 1); write it as netCDF, CSV
or JSON instead. An existing `OUT` must be a regular file: a directory, a FIFO, a device or
a symbolic link is a usage error (use `-o -` to write to a pipe).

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
range. Times are `yyyy-mm-dd[Thh:mm[:ss[.fff]]][Z]`, always UTC. MetOceanData's
`yyyyMMddhhmmss`, which it read as local time, is refused with a hint.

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
has one mark per line: `lon, lat, ground, observed, modeled[, difference]`. A modeled value
at or below -999 counts as dry and is left out.

| Option | |
|---|---|
| `--units ft\|m` | Required: the unit of the file's elevations. The file does not say, and the lengths of the report, the default class breaks and the elevation bound (1e4 m) depend on it; a silent default would mislabel the results. |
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
wet mark. An error on a break counts in the class above it.

The JSON report is one object, `{"format":"metoceanviewer-hwm-stats","version":"1.0",
"unit","marks","wet","dry","fit":"free"|"through_origin","slope","intercept","r_squared",
"mean_error","error_stddev","classes":{"breaks":[7],"counts":[8],"dry"}}`. Lengths are in
`unit`. `intercept` is `null` through the origin. `r_squared` and `error_stddev` are `null`
where the text says `n/a`. Numbers are the shortest text that reads back as the same
double, and the breaks are the numbers given (or the defaults), exactly.

**Differences from MetOceanHWMStats.** The standard deviation divides by n − 1; MetOceanHWMStats
divided by n. Through the origin, R² is the uncentred `1 − SSres/Σy²`, as R and statsmodels
report it; MetOceanHWMStats centred the denominator. `-f FILE` and `-z` become the argument
and `--through-origin`; the old spellings are usage errors that name the new ones.
MetOceanHWMStats never said what unit its numbers were in.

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
for scripts: `usage.<error>`, `file.<operation>`, `parse.<error>`, `netcdf.<operation>`,
`format.<error>`, `warning.<warning>`, `hwm.<error>`, `cancelled`, `no_data` or `internal`.
`--quiet` drops the warnings; errors always print. Text taken from a file or a path is
printed with `\xNN` for every byte that is not printable UTF-8, and for every character a
terminal would act on (control characters, including the C1 controls U+0080–U+009F, and the
bidirectional overrides U+202A–U+202E and U+2066–U+2069), so a hostile file cannot drive or
disguise the terminal.

## 4. Exit codes

| Outcome (first matching row) | Exit |
|---|---|
| usage error | 2 |
| interrupted, nothing written | 130 |
| failure | 1 |
| partial result | 4 |
| no data | 3 |
| success | 0 |

## 5. Output, broken pipes and interrupts

- **Strict output.** A file is written atomically and streamed as it is made, so the
  output text is never held whole: after any failure the target is as it was and no
  temporary file remains. Standard output is buffered whole and written once,
  only when the run succeeds.
- **Broken pipe.** A reader that leaves early (`metocean-data ... | head`) is not a failure:
  the run ends quietly with the code it would have had, on every platform. Any other error
  writing standard output is a failure (exit 1).
- **Interrupt.** The first Ctrl-C (SIGINT; on Windows also Ctrl-Break) asks the run to stop.
  Reading stops at its next check; writing checks between its chunks (64 KiB of text, or
  one netCDF data variable) and once more just before it replaces the target, and then
  leaves the target as it was. The file being in place is the decision point: exit 130
  always means the target is untouched, and a run whose output was committed before the
  interrupt took effect ends as a success (0). A program started in the background with
  Ctrl-C ignored keeps ignoring it.
- **Second interrupt.** A second Ctrl-C ends the process at once with 130. A write in
  progress then leaves its temporary file, `.mov-<16 hex digits>.tmp` beside the target;
  the target itself is still either the old file or none.

## 6. For contributors

The design is `docs/providers-design.md` §9; §9.5 lists where the build differs from it.
`fetch` and `stations` (providers-design §9) and `tides` and `harmonics`
(`docs/harmonics-engine.md` §7.8) join this command line later.

| File | |
|---|---|
| `src/cli/include/mov/cli/command.hpp` | `Command`: the typed command line. The output type cannot hold netCDF to standard output; `ClassBreaks` keeps the breaks as given. |
| `src/cli/include/mov/cli/to_command.hpp` | `to_command(args) -> expected<Command, UsageError>`: pure and Qt-free. The command table (`CommandSpec`) holds each command's options and its builder. |
| `src/cli/include/mov/cli/outcome.hpp` | `StationOutcome`, `RunOutcome` (a chain whose join is the later outcome), `exit_code` and `commits_output`, exhaustive switches. |
| `src/cli/include/mov/cli/describe.hpp` | `Diagnostic`, `describe(...)`, `printable`. The one place where io and core errors and warnings become text (`docs/core-design.md` §2.12): variants are visited, and every enumerator has a table row checked against its enumerator order at compile time. |
| `src/cli/include/mov/cli/run.hpp` | `Services` (standard streams, interrupt flag, clock), `Reporter`, `render`, `run(args, services) -> int`. |
| `src/cli/include/mov/cli/terminal.hpp` | The interrupt handler and the standard streams (POSIX and Windows). |
| `src/cli/convert_command.cpp` | `convert`: the table of which input takes which option (`option_rules`), the validated inputs of each reader, the commit. |
| `src/cli/hwm_stats_command.cpp` | `hwm-stats`. |
| `src/cli/main.cpp` | Hands argv, the terminal and the clock to `run`. |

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
