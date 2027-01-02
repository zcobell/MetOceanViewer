# Sessions, format `metoceanviewer-session` 1.1 draft

Normative spec of a `.movs` file: what a user of MetOceanViewer v5 has open, with its data, in one
file that can be opened later, on another computer or without the network. It is published so that a
third party can read or write a session without reading our code. **It is a draft:** until it is
declared final the format can change without a new version. A change may add members, and what was
written before it is still read (§10).

The structure of each line is in
[`docs/schemas/session-v1.schema.json`](schemas/session-v1.schema.json) (JSON Schema draft 2020-12).
This text is authoritative where the two differ, and §6 lists the rules a schema cannot express. Why
the format is as it is, and how the application uses it, is in `phase6-design.md` §6. MetOceanViewer
reads and writes it in `io` (`mov/io/session.hpp`).

The keywords MUST, SHOULD and MAY are used in the RFC 2119 sense.

Contents: 1 the file, 2 the lines, 3 the header, 4 the data, 5 limits, 6 reading, 7 versions,
8 writing, 9 what is not in a file, 10 tests, 11 worked example.

---

## 1. The file

| Aspect | Rule |
|---|---|
| Text | Lines of UTF-8, each ended by `\n` and each one JSON document (RFC 8259): an object. No empty line, and no byte order mark at the start of any. A reader accepts a last line without its `\n`. |
| Packing | One gzip member (RFC 1952) around all of the text, with nothing after it. A writer packs; a reader MUST take the plain text too. |
| Extension | `.movs`. The content decides, not the name: line 1 tells a session from any other file. |
| Numbers | JSON numbers, finite. A writer gives the shortest text that reads back as the same double, and `-0.0` for negative zero: `-0` is the integer 0, which has no sign. A number too small for a double reads as the nearest one, zero included; one too large is an error (§6). |
| Missing | `null` for a missing value in a series, and where a table below names it. Any other thing that is absent is left out. |
| Times | Integers: milliseconds since 1970-01-01T00:00Z, UTC, at most 2⁵³−1 either way. `saved` alone is text, `YYYY-MM-DDThh:mm:ssZ`. |
| Heights and lengths | Meters where the name says so (`_m`) and in `marks`; a series is in its column's `unit`. |
| Text values | Without U+0000, at most 4 KiB each. |
| Places | A layer, station, column, axis or answer is named by its place, counted from 0. |

## 2. The lines

In this order, and no other:

| Line | How many | What |
|---|---|---|
| `{"format":"metoceanviewer-session","version":"1.0","requires":[]}` | 1 | what the file is (§7); at most 4 KiB with its `\n` |
| `{"application":…,"saved":…,"display":…,"work":…,"view":…,"answers":n}` | 1 | everything but the data (§3) |
| `{"answer":{…}}` | `answers` of line 2 | what a network answered, without its series (§4.1) |
| `{"axis":[…]}` | any | the time axes of all series (§4.2) |
| `{"series":{"layer":…}}`, `{"marks":{…}}` | those that `work.layers` declares | the data of the layers: layer by layer, in a layer station by station, in a station column by column; one line for all marks of a layer (§4.3, §4.4) |
| `{"series":{"answer":…}}` | those that the answers declare | the data of the answers: answer by answer, column by column |

So a reader knows after line 2 how many answers must come, and after those which data lines: a file
that was cut is told from a whole one also when it is not packed. It can turn each line into values
before it unpacks the next.

---

## 3. The header, line 2

`?` marks a member that may be absent. Every other one MUST be there.

| Object | Member | What |
|---|---|---|
| line 2 | `application` | the version of the program that wrote the file, `5.0.0`, `5.0.0-beta.1` or `5.0.0-dev`: text for information, which no reader compares |
| | `saved` | when |
| | `display` | `units`? (`metric`, `english`) and `zone` (`utc`, or as the setting `defaults/displayZone` has it): for information, a reader changes no setting for it |
| | `work` | what the user has made |
| | `view` | where the user was looking |
| | `answers` | how many `answer` lines follow |

### 3.1 `work`

| Object | Member | What |
|---|---|---|
| `work` | `layers` | the layers, in the order of the list |
| | `types` | the station types that were switched on or off: token to `true` or `false`. A token a reader does not know is kept and is no error |
| | `pairing` | `tolerance_m`?: how far a partner that is looked for may be, whole meters from 1 to 10,000; absent while the session follows the application's own setting. `manual`: the pairs made by hand, at most one for a station. `against_tide`?: the layers whose water level is compared with the predicted tide and not with a measured one, each once and with the `role` `model`; absent for none |
| | `compare`? | the compared stations; absent when there are none |
| a layer | `name` | as the list shows it |
| | `source` | the name of the file it came from, **without its folder**: `/` and `\` are errors |
| | `shown` | whether it is on the map |
| | `stations` or `marks` | exactly one of the two |
| `stations` | `kind`? | what the file was, for information: `station_netcdf`, `foreign_cf_netcdf`, `legacy_station_netcdf`, `adcirc_netcdf`, `dflow_netcdf`, `imeds` or `adcirc_ascii` |
| | `role` | `model` or `observations` |
| | `color` | `{"slot":n}`, a place in the application's palette (0 to 255; one that the palette does not have is for the reader to replace). The places so far, which never change: 0 pink, 1 ochre, 2 violet, 3 teal, 4 orange, 5 green, 6 gray, 7 blue. Or `{"rgb":[r,g,b]}`, 0 to 255 each |
| | `line`? | how the layer's lines are drawn: `solid`, `long_dashes` or `dotted`; absent is `solid` |
| | `time_shift_ms` | how much later the layer's times are shown; the axes are without it |
| | `columns` | 1 to 64, below |
| | `station` | the stations: `id` (unique in the layer), `name`, `lon`, `lat`, `native`? (`x`, `y`, `epsg`: the position in the file's own coordinates), `network`? (the token of a source, as in [`station-netcdf.md`](station-netcdf.md)) |
| a column | `quantity` | a token of the registry (`station-netcdf.md` §6), or the file's own name |
| | `standard_name`? | the CF standard name of a quantity that is not in the registry. With a token of the registry it says nothing (§7) |
| | `label`?, `unit`?, `datum`? | as the file had them. The series are in this unit and on this datum |
| | `stated`? | what the user said of the column: `quantity`?, `unit`?, `datum`? |
| | `shift`? | `{"raise_m":n}`: every height raised. `{"rebase_m":n,"from":datum,"onto":datum}`: put on another datum, `n` being the height of `from`, the one they are on, above `onto`. `{"add":n}`: a number in the column's unit, to what is no height |
| `marks` | `unit` | `m` or `ft`: the unit of the heights in the file the marks came from, as the user said it. The classes are edited in it, and an export is written in it. It is not the unit that heights are shown in, which is the application's. Every height and break here is in meters whatever it says |
| | `breaks_m` | the 7 limits of the error classes, increasing |
| | `plot` | `intercept` (`free`, `through_zero`) and `band` (1, 2 or 3 standard deviations, or `null`) |
| a pair | `layer`, `station` | a station of a run |
| | `with` | its partner: `{"network","id"}` or `{"layer","station"}`, neither the station itself nor one of a layer whose `role` is `model`; `null` for "none" |
| `compare` | `range` | the range asked for, §3.3 |
| | `measure` | `{"of":…}`: `observed`, `predicted` or `residual`; `model` or `model_minus_observed` with `layer`, a layer of stations |
| | `members` | 1 to 6: `slot` (0 to 5, each once), `shown`, `station` (§3.4; none twice, whatever is asked of it) |

The settings of a column are applied by whoever draws it, in the order `stated`, `shift`; the series
are always as the file had them. They fit the layer's columns:

- `stated` says only what the column does not: a `quantity` where the column's is `value`, and none
  that another column has or is stated to be; a `unit` that measures the quantity; a `datum` where
  the quantity can have one, but never `STND` or `CD`, which are another height at each station. What has a
  datum then has no unit but one of length.
- A height is what can have a datum and is in a unit of length. Heights are raised or put on another
  datum: `from` is the one they are on, stated or not, and `onto` is not the same; neither is `STND` or `CD`.
  Anything else is added to. To raise by 0 or to add 0 is no shift.

**Whether a series is a height is for the reader's own registry to say**, which can be newer or older
than the writer's (§7). All three shifts add one number, so a reader calls a shift what it is in its
own version, and draws the same numbers. For a column in a unit of length, stated or not:

- `raise_m` and `rebase_m` of what can have no datum are an `add` of the same length, in the column's
  unit;
- an `add` to a height is a `raise_m`;
- a `stated.datum` of what can have none is dropped, like the column's own `datum`
  (`session_datum_dropped`).

Settings that then do not fit (a rebase from another datum than the heights are on, another unit than
the one that the file itself says) are no damage, in any version. The reader leaves out the whole
layer, with all that refers to it (`session_settings_unfit`), and never shows it as if nothing were
set.

### 3.2 `view`

| Member | What |
|---|---|
| `camera` | `lat`, `lon`, `zoom` |
| `range`? | the range of the selected station, §3.3 |
| `selected`? | a station (§3.4), or `{"layer","mark"}`: a mark of a layer of marks |
| `window`? | `{"from","to"}`: the part of the time axis that the chart shows |
| `picked_datum`? | the datum that the user last picked of a CO-OPS station, for the next one |
| `compare`? | how the compared stations were looked at; there exactly when `work` has a `compare`. `at`?: `{"from","to"}`, the instants that its `range` was (§3.3), absent while nothing was asked for. `highlighted`?: a `slot` that is taken. `comparing`: whether the compared stations are what is shown |

An open scatter plot is not saved, neither that it is open nor of which layer: a session opens with
what stood behind it, the selected mark or station. How each layer is plotted is saved with the
layer (its `plot`).

### 3.3 A range

`{"latest_ms":n}`, the last `n` milliseconds before now, or `{"from":t,"to":t}`.

An `at`, of an answer or of the `compare` of `view`, says which instants the `range` was when it was
asked, and MUST agree with it: the same two for a range with `from` and `to`, and `latest_ms` apart for the other.

### 3.4 A station

One of these. What is asked of a station is absent as a whole when nothing was ever picked.

| Station | Members |
|---|---|
| NOAA CO-OPS | `"network":"noaa_coops"`, `id`; when picked: `product`, `interval`?, `datum`, `datum_by` |
| USGS | `"network":"usgs"`, `id`; when picked: `parameter`, `sublocation`?, `datum_by`? |
| NDBC | `"network":"ndbc"`, `id`, `column`? (a quantity) |
| of a layer | `layer`, `station` |

- `id` is in the network's canonical form ([`station-catalog.md`](station-catalog.md) §5).
- `product` and `interval` are the words of the CLI ([`cli.md`](cli.md)): `water_level`,
  `predictions`, `observed_vs_predicted`, a meteorological product, or `air_gap`, which has no
  `interval`. `datum` is always written with a product, also with one that has none.
- `datum_by` says who picked the datum: `default`, `run` (a run it is compared with) or `user`.

---

## 4. The data

### 4.1 `answer`

What a network answered, so that it can be shown without the network and refreshed.

| Member | What |
|---|---|
| `range`, `at` | the range asked for, and the instants it was (§3.3) |
| `station` | a station of a network, with what was asked of it (§3.4): for CO-OPS and USGS that MUST be there, for USGS without `datum_by` |
| `fetched` | when the answer came |
| `name`, `lon`, `lat` | the station's |
| `site` | for USGS, and for no other: the series of the site, as `usgs.series` of a station catalog (`station-catalog.md` §6.2) |
| `columns` | one for each of its series (at most 64, and none for an empty answer): `role` (`observed`, `predicted`, `other`), `quantity`, `standard_name`?, `label`?, `unit`?, `datum`? |

### 4.2 `axis`

`{"axis":[[start,step,count],…]}`: runs of times, one after the other. A run is `count` times from
`start` on, each `step` milliseconds after the last. `step` and `count` are at least 1; a run of one
time has a step too, which says nothing. All times increase, over the runs too. No runs are an axis
without times.

Series with the same times name the same axis. A reader MUST take two axes that are equal, and an
axis that nothing uses.

### 4.3 `series`

| Member | What |
|---|---|
| `layer`, `station`, `column`; or `answer`, `column` | whose data |
| `axis` | its times. All columns of a station name the same |
| `value` | one for each time: a number, or `null` for a missing one |
| `dry`? | which of the missing values are dry: runs `[first,count]`, at least one, in order and none over another. `first` is counted from 0, `count` is at least 1, and `value` MUST be `null` in all of a run. Absent when none is dry |

### 4.4 `marks`

`{"marks":{"layer":0,"mark":[[lon,lat,ground,observed,model],…]}}`, the heights in meters, `null`
for a mark that is dry in the model.

---

## 5. Limits

A reader and a writer keep the same ones, so what is saved can be opened. They are part of the
format: a file past one is refused.

| What | At most |
|---|---|
| line 1, with its `\n` | 4 KiB |
| line 2 | 16 MiB |
| any other line | 128 MiB |
| all of the text | 4 GiB |
| in memory, all together: 16 bytes a value, 8 a time, 64 a series, 64 an axis, 48 a mark, and the text of the `answer` lines | 1 GiB |
| layers | 1,000 |
| stations of a layer | 131,072 (2¹⁷) |
| columns of a layer, and of an answer | 64 |
| values of a series, and times of an axis | 4,194,304 (2²²): 40 years at 6 minutes |
| runs of an axis | 1,048,576 (2²⁰) |
| marks of a layer | 1,000,000 |
| answers | 1,000 |
| compared stations | 6 |
| pairs made by hand | 100,000 |
| switched types | 1,024 |
| series of a USGS site | 4,096 |
| names in `requires` | 64 |
| a text value (but those of `site`) | 4 KiB |
| nesting | 16 |

- **Memory** is counted for what is kept, not for the text: an axis counts once in each layer and
  once for each series of an answer that has it, since each keeps its own. It is counted before the
  values are made: `[0,1,4194304]` is a few bytes and 32 MiB of times.
- **Line 1** is short because it tells a session from other files: it is looked for in the first
  64 KiB of the text.
- **Written again**, a file must be within the limits too: other writers may write shorter than §8
  does (`1e22` for `1e+22`). A reader refuses a file that it could not save.

---

## 6. Reading

Line 1 is read and judged alone, before anything else of the file. After that the first error ends
the reading; nothing of a damaged file is given.

| The file | Error |
|---|---|
| line 1 is over 4 KiB, no JSON object, or has another `format` | `not_this_format` |
| `version` is not `<major>.<minor>` | `bad_version` |
| another major version | `unsupported_version` |
| a name in `requires` that the reader does not know | `unsupported_feature`, with the name |
| the gzip stream ends early, is damaged, or has something after it | `bad_gzip` |
| a line is no JSON, not UTF-8, empty, or starts with a byte order mark | `not_json` |
| `saved` is no time | `bad_date` |
| a member is missing, repeated, of another kind, or not known (§7); a word is not known; an `at` that `range` was not; a `compare` in `view` and none in `work`, or the other way round; a dry sample that has a value; a `dry` without a run; a station that is paired twice, with itself or with a run, or compared twice; the columns of a station with different axes | `bad_member` |
| a place that is not there; a number beyond a double; a number, time or position out of its range; times that do not increase | `out_of_range` |
| fewer or more values than times, or `answer` lines than `answers`; the file ends before its last data line | `count_mismatch` |
| a known line in another place than §2 gives it, or twice | `wrong_order` |
| a limit of §5 | `too_large`; `over_limit` when written again |
| two stations of a layer with one `id`, or two columns with one `quantity` | `duplicate_station_id`, `duplicate_quantity` |

All but the first four and the last carry the line and, where there is one, the column.

---

## 7. Versions

`version` is `<major>.<minor>`. A **major** version may change anything; a reader refuses one that it
does not know. A **minor** version only adds. Line 1 stays as it is in all versions: `format`,
`version` and `requires`, in at most 4 KiB.

- **`requires`** names what a reader must know to read the file without drawing something wrong. A
  minor version that adds a member beside known ones which changes the numbers (say, `clip` in a
  column) names it there: an older reader would ignore the member and draw a wrong height. A new
  alternative (say, another kind of `shift`) needs no name, since the layer is left out (below). A
  reader that does not know a name refuses the file. Neither 1.0 nor 1.1 knows a name; both write an empty
  list. **A limit of §5 that is raised** needs a name too, in the files that need the room: to an
  older reader they are damaged.
- **A file of the reader's own minor version or an older one** may have nothing that the reader does
  not know: an unknown member, word or line is an error. The words (datums, products, units, kinds,
  measures and so on) are those of the minor version: one more of any is a new one. So are the
  quantities in `stated.quantity` and in the `column` of an NDBC station, and there alone: as the
  `quantity` of a column, a token that is not known is the file's own, in any version.
  **1.1** (January 2027) adds the datums `ODN`, `NHN`, `NN`, `NN2000`, `CD`, `AHD`, `TP`, `CGVD28` and `CGVD2013`, in every place of a datum but two (`picked_datum` and
  the `datum` of a CO-OPS station are CO-OPS' own nine), and the tokens of the networks of plain gauges
  as the `network` of a layer's station. What is picked of a plain gauge is not in it yet.
  **A file says the lowest version that has all it uses**, so that one without any of these says `1.0`.
- **A network of this format that the program does not serve** is no error, in a file of any minor version:
  the file is as its version says, and the program lacks the network. Its station, selection, pair or
  answer is left out, with the warning for it below, and its `network` in a layer's station is absent. A
  word that names no network of the version is an error, as any other.
- **The registry of quantities grows**, and a token that was a file's own when it was written can be
  one of the registry now. The registry wins: a `standard_name` beside it is ignored, and a `datum`
  that the quantity cannot have is dropped (`session_datum_dropped`). A height can so become none, and
  its shift a number that is added (§3.1). That is no error in any version. An older reader, to which
  the token is the file's own, goes the other way.
- **A file of a newer minor version** is read as far as it is known, with the warning `minor_newer`:
  - an unknown member or line is ignored and counted (`newer_content_ignored`), and so is each
    unknown word, whatever comes of it below;
  - where an object is one of several that are told apart by their members (a color, a `shift`, a
    range, a station, what is `selected`), one that has none of those and a member that is not known
    is an unknown word. One that has none and nothing else is damage;
  - an unknown word in a layer, and a layer with neither `stations` nor `marks`, leaves out **the
    whole layer** with its data lines (`session_layer_dropped`): a height without its new datum would
    be a wrong height;
  - some words are for information or have a plain "none": they read as absent. These are the `kind`
    and the `line` of a layer, the `network` of a layer's station, `units`, `picked_datum` and the `range` of
    `view`;
  - an unknown network or word leaves out that compared station, selection, pair or answer
    (`session_station_dropped`, `session_selection_dropped`, `session_pair_dropped`,
    `session_answer_dropped`), and an unknown `range` of `compare` all of it
    (`session_compare_dropped`). With its last station `compare` goes too;
  - what refers to a layer that was left out goes with it, and a `measure` that is unknown or
    refers to one is `observed` (`session_measure_replaced`). Places are checked before anything is
    left out, and mean the places in the file.

  A range is taken as long as it is. Whoever opens a session MUST NOT ask a network for much data
  that nobody has asked for since: MetOceanViewer holds back what takes many requests until the user
  says so.

  Damage is damage in a newer version too: everything else of §6 holds. A reader SHOULD NOT save
  over a file from which it left something out.

## 8. Writing

A writer MUST write only what a reader of §6 takes, and writes the members in the order of the
tables above, each once, and no space between them. It writes the lowest minor version that has all
the file uses, so that a file without news can be opened by an older reader. MetOceanViewer refuses
to write a session that is past a limit (`over_limit`, with the limit's name) or has what the format
does not (`bad_option`, `bad_encoding`, `noncanonical_unit`, `time_out_of_range`), and tells before
it writes (`check_session`). It writes to a file beside the target and puts that in its place at the
end: an error or a cancelled save leaves the old file.

## 9. What is not in a file

The path of any file, the USGS key, the Mapbox token, the user's name or any setting. `source` is a
file's name alone. Text that a file or a network gave (names, labels) is written as it was given.
A reader MUST NOT follow or open anything that a text of a session names.

## 10. Tests

- `tests/io/test_session.cpp`: round trips by value, each rule of §6 and §7, each limit, cut and
  exchanged lines, gzip bombs, a save stopped at every line.
- `tests/fixtures/io/session/`: files of version 1.0 that every later reader must read, and
  `worked_example.jsonl`, which is §11.
- `tests/io/test_session_laws.cpp`: 2,000 sessions made up from fixed seeds: what can be written is
  read back as it was.
- `tests/io/fuzz_session.cpp`: what the reader takes, the writer writes, and it reads back the same.
  `fuzz_session_series.cpp`: a `series` line read without the JSON parser and with it.
- `tools/check_json_schemas.py` validates each line of the fixtures against the schema.

## 11. Worked example

A run with one station and its marks, compared with a CO-OPS station. The text, before gzip:

<!-- worked-example:begin -->
```json
{"format":"metoceanviewer-session","version":"1.0","requires":[]}
{"application":"5.0.0","saved":"2026-10-01T00:00:00Z","display":{"units":"metric","zone":"utc"},"work":{"layers":[{"name":"Ike, run 3","source":"fort.61.nc","shown":true,"stations":{"kind":"adcirc_netcdf","role":"model","color":{"slot":2},"time_shift_ms":0,"columns":[{"quantity":"water_level","unit":"m","datum":"MSL","shift":{"rebase_m":0.11,"from":"MSL","onto":"NAVD88"}}],"station":[{"id":"8761724","name":"Grand Isle","lon":-90.25,"lat":29.5}]}},{"name":"Marks","source":"marks.csv","shown":true,"marks":{"unit":"m","breaks_m":[-1.5,-1,-0.5,0,0.5,1,1.5],"plot":{"intercept":"free","band":null}}}],"types":{"ndbc":false},"pairing":{"tolerance_m":1000,"manual":[{"layer":0,"station":0,"with":{"network":"noaa_coops","id":"8761724"}}]},"compare":{"range":{"from":1790812800000,"to":1790813520000},"measure":{"of":"model_minus_observed","layer":0},"members":[{"slot":0,"shown":true,"station":{"network":"noaa_coops","id":"8761724","product":"water_level","interval":"6m","datum":"NAVD88","datum_by":"run"}}]}},"view":{"camera":{"lat":29.5,"lon":-90,"zoom":7.5},"range":{"latest_ms":259200000},"compare":{"at":{"from":1790812800000,"to":1790813520000},"comparing":true}},"answers":1}
{"answer":{"range":{"from":1790812800000,"to":1790813520000},"station":{"network":"noaa_coops","id":"8761724","product":"water_level","interval":"6m","datum":"NAVD88","datum_by":"run"},"at":{"from":1790812800000,"to":1790813520000},"fetched":1790814000000,"name":"Grand Isle","lon":-89.9567,"lat":29.2633,"columns":[{"role":"observed","quantity":"water_level","unit":"m","datum":"NAVD88"}]}}
{"axis":[[1790812800000,360000,3]]}
{"series":{"layer":0,"station":0,"column":0,"axis":0,"value":[null,0.25,0.5],"dry":[[0,1]]}}
{"marks":{"layer":1,"mark":[[-90,29,1.5,3.25,3],[180,-0.0,-2,0.1,null]]}}
{"series":{"answer":0,"column":0,"axis":0,"value":[0.31,null,0.62]}}
```
