# MetOceanViewer v5 — Phase 2 design: `mov::core` and `mov::io`

Status: **as built** (Phase 2 end, 2026-10-09; §2.13, the provider vocabulary, is
Phase 3's WP P1). The public headers under
`src/core/include/mov/core/` and `src/io/include/mov/io/` are the contract: every
declaration documents its own preconditions, errors, ownership and threading. This page
holds what a header cannot: the decisions and their reasons, the measured numbers, the
test plan, and what is deferred or unverified. Where this page and a header disagree,
the header is right and this page has a bug.

Inputs:
- `docs/rearchitecture-plan.md` (plan; decisions D1–D31)
- `docs/legacy-formats.md` (LF)
- `docs/provider-apis.md` (PA)
- `docs/v5-extras.md` (EX)
- `docs/station-netcdf.md` (SN, the normative file spec; §5.6 here is its C++ API)

Bug tags: `B#` = plan §1.2, `N#` = LF §14, `A#` = LF §13 ambiguity, `D#` = plan §6 decision.

---

## 0. Decisions (summary)

| # | Topic | Decision |
|---|---|---|
| C1 | Sample | `Sample` = `Missing` \| `Dry` \| finite `double` (16 B), **finite by construction**: `Sample::of(double) -> optional<Sample>`. The single lossy total factory is `finite_or_missing(double)`. `Dry` is allowed on any quantity. |
| C2 | Time order | `TimeSeries` times are **strictly increasing** (owner, SN-Q6). Lenient sources (IMEDS, the ADCIRC ASCII hot-start overlap, foreign and legacy station netCDF, D30.3) go through the total `normalize` / `normalizing_order` rule (stable sort, first of equal times kept) and report through warnings. v5 station files and model netCDF call `make` and reject disorder (`time_not_increasing`). |
| C3 | Meta | `SeriesMeta::make` is total (no datum field); a datum enters only through `assume_datum`, which checks `datum_applicable(quantity)` (a datum-carrying registry quantity, or a generic one that `datum_free_tokens` does not list). An engaged unit or datum changes only through `convert` or `shift`; `assume_unit` and `assume_datum` apply only when the field is unset (`already_set` otherwise, even for the same unit). |
| C4 | File records | `StationTable` (core) is the record every file reader returns and every file writer takes: an ordered schema of `SeriesMeta` unique by token, an axis pool, and per station one axis index plus one sample column per schema entry. Model output has one shared axis, so no time vector is duplicated per station. Indices are the strong types `StationIndex` and `ColumnIndex`. |
| C5 | Positions | Projected to WGS84 `Location` at the read boundary (`FileStation.location`). The native point is kept as optional metadata. |
| C6 | Units | `Measure<UnitEnum>` (Length, Speed, Pressure, Discharge) in SI. The runtime `Unit` variant is built only through `parse_unit` (`""` → `nullopt`). The affine `Temperature` value type is deferred (§9.3); `TemperatureUnit` (celsius, fahrenheit, kelvin) stays as a `Unit` alternative. |
| C7 | Quantities | `QuantityId = variant<GenericQuantity, Quantity>`, default the generic `value`. The registry is SN §6 plus `difference` (§2.5). `GenericQuantity` keeps the token and standard name and can only be built by parsing. |
| C8 | Errors | Errors are narrow per function inside core. io and each layer above have **one** error variant (`io::Error`). Provided: a generic `lift<V>` and `Read<T>` (value plus warnings) as a writer monad (`transform`, `and_then`, `and_then_read`, and the applicative `collect` / `collect_read`). `describe()` is called only at the edge. |
| C9 | Dry and sentinel rules | D16 (`raw <= -999` → `Dry`) applies **only to model-output readers**: ADCIRC elevation (ASCII and nc) and HWM modeled values. IMEDS masks only the **exact** legacy sentinels −99999, −9999, −DBL_MAX and −1.7977e+308 (v4's printed −DBL_MAX, N18), giving `Missing` plus a count warning. ADCIRC non-elevation outputs: `raw <= -999` → `Missing` (fill, N7 partner rule). D-Flow: no dry rule (SN §8.2). Fortran `NaN`/`Inf`/`****` tokens in model text → `Missing` plus a count warning. |
| C10 | HWM | Moments monoid with private state, folded left in order. σ uses `n−1` (D17). R² through the origin is **uncentered**, `1 − SSres/Σy²` (D25). `LinearFit = variant<ThroughOrigin, Free>`. |
| C11 | Threading | **No mutex in io.** io's netCDF functions are documented as not thread-safe. The **caller serializes**: providers and app own one serial queue (`providers::SerialQueue`, `docs/gui-design.md` §3.4; the CLI's writer is one too). Every `nc_*` call goes through one choke point, which asserts against concurrent or re-entrant entry in debug builds. Reads go in bounded blocks and poll a `core::StopToken` (`stop_token.hpp`, a predicate wrapper, not `std::stop_token`; io names it `io::StopToken`) between them. |
| C12 | Sizes and names | Every count is computed with `checked_product`. `ReadLimits` (elements, attribute bytes, text bytes, elements per block, result bytes) is enforced before allocation, and exceeding it gives `too_large`. Selection is required (`StationSelection`), never defaulted to all. Every netCDF name parameter is an `NcNameRef` (non-empty, NUL-terminated, at most `NC_MAX_NAME` bytes, no embedded NUL; literals are checked `consteval`). |
| C13 | Time arithmetic | Every file time goes through `checked_time` (a floating-point and an integral overload, both taking the unit as `std::chrono::milliseconds`). It rejects non-finite values, offsets beyond 2^53 ms and overflow. `CfTimeUnits` stores an integer unit in milliseconds; `CfClock` checks the (units, calendar) pair once per variable. |
| C14 | Ids and names | ADCIRC and D-Flow ids are the 0-based index. A station without a name keeps an empty one: no reader makes one up, a display shows the id, and only the station netCDF writer substitutes `"Station <id>"`. ADCIRC netCDF reads `station_name`. Legacy sources cut names at the first NUL, then collapse white space; bytes that are not UTF-8 become U+FFFD with a warning. v5 CF files keep names exactly; an embedded NUL there is `bad_encoding`. Duplicate ids in lenient sources (IMEDS, foreign and legacy netCDF) get `#2`, `#3` suffixes plus a warning. |
| C15 | Station netCDF | Reads v5 (L1/L2), foreign CF-DSG (all five layouts: CF 9.3.1–9.3.4 and the scalar station of 9.2) and legacy v4 files. The CRMS dialect is `not_this_format`. Writes v5 only. The `<q>_status` variable is written iff at least one sample of that column is `Dry`. `vertical_datum` is written whenever the meta datum is engaged. |
| C16 | Atomic writes | Unique temp file created exclusively → body → close → fsync file → rename → fsync dir (§4.4). A netCDF file is built in memory first, so the library never touches the disk. The netCDF write capability is `nc::NewFile`, which only `write_netcdf_atomic` constructs; a failed body abandons the file in memory (end define mode, then `nc_abort`) and the temp file is removed. A fault can be injected at every stage. |
| C17 | IMEDS write (D15) | Values `{:14.6f}`, coordinates `{:.6f}`, times floored to whole seconds, non-values omitted. |
| C18 | CSV (D27, §9.1) | Long format, one row per sample, with a `status` column. Text cells starting with `= + - @ \t \r` get a `'` prefix (formula injection). Numeric and time cells, which the writer formats itself, are exempt. |
| C19 | Projection | `to_location` and `Projector` live in **io** with PROJ as a private dependency (core stays standard-library only). Projection runs at the read boundary. |

---

## 1. Toolchain constraints

### 1.1 Rules

| Feature | Rule |
|---|---|
| Floating `from_chars` (Apple libc++ lacks it through LLVM 20) | Only through `io::detail::parse_double`. Gate `__cpp_lib_to_chars >= 201611L`; the fallback is `strtod_l` / `_strtod_l` with an owned C locale object. Both implementations are always compiled and tested, and macOS runs the `strtod_l` path in production. |
| `std::chrono::parse`, `std::chrono::tzdb`, `zoned_time`, `std::print` | Not used (missing or inline-only on Apple targets for LLVM 18–19). Dates are parsed by hand (`core::parse_utc_datetime`, `io::parse_cf_time_units`, `io::detail/civil_time.hpp`), all on `sys_time`. |
| `views::zip`, `views::chunk_by`, `views::repeat`, `ranges::fold_left`, `ranges::contains`, `ranges::to` | Used (decision 46: the floor is Xcode 16.4, GCC 14, libc++ 18, MSVC 17.10). Probed without a guard, so an older library fails the build. A vector is collected with `core::to_vector(view)` (`to_vector.hpp`: one pass, one allocation when sized), not `ranges::to<std::vector>`: libstdc++ 14 has no `from_range` constructor, so a `transform` view is appended without a reserve, and libc++ (like MSVC's STL) walks a `filter` view twice to count it. Where `ranges::to` is used, only in its call form: the pipe form `view \| ranges::to<C>()` does not compile with Clang 20 and libstdc++ 14.2 (`forward_like` in the range adaptor closure). `zip` truncates to its shortest range: check equal sizes before zipping unless a type guarantees them. Bound every `iota`. Do not write through a `zip` over `vector<bool>` (proxy references). Ordered folds feeding golden values use `std::accumulate` or `fold_left` (same left-to-right order), never `reduce` / `transform_reduce`, unless the join is exact. |
| `views::enumerate`, `adjacent`, `pairwise`(`_transform`), `slide`, `chunk`, `stride`, `zip_transform`, `join_with`, `cartesian_product`, `as_const`, `as_rvalue`; `ranges::find_last`, `fold_left_first`, `contains_subrange`, `starts_with`, `append_range`, `ranges::iota` (the algorithm) | Not used (missing from libc++ 18 or GCC 14). Instead: `zip(views::iota(0uz, n), r)` with a bounded `iota` for `enumerate`; `adjacent_find` or `zip(r, r \| views::drop(1))` for adjacent pairs; `core::joined`-style named helpers for `join_with`. |
| `std::stop_token` | Not used (Apple libc++ ships it only with `-fexperimental-library`). `core::StopToken` (`stop_token.hpp`; `io::StopToken` in io) wraps a predicate, which also lets the app pass `QPromise::isCanceled`. It moved from io to core in Phase 3, as `Cancelled` did, so the tide engine can take it. |
| `constexpr` `<cmath>` (`fabs`, `llround`; P0533) | Not used in constant expressions (Clang 20 with libstdc++ 14 refuses). `core/detail/numeric.hpp` works on the bit pattern. `constexpr std::isfinite` is detected by the probe, not required (MSVC STL). |
| `constexpr` `variant` holding a `std::string` (`Unit`, `QuantityId`) | Production code never constant-evaluates one. Tests that do are gated by `MOV_TEST_CONSTEXPR_VARIANT` (`__cpp_lib_variant >= 202106L`; `tests/support/include/mov/test/toolchain.hpp`) and run the same check at run time on libc++ 18 and 19. |
| `std::function_ref` (C++26) | Not used; constrained template parameters instead. |
| FMA contraction | `-ffp-contract=off` on every first-party target on GCC and Clang (`cmake/ProjectOptions.cmake`): otherwise `a * x + b` fuses on arm64 and `-march` builds, and `Affine` results differ in the last bit between compile time, x86-64 and macOS arm64. MSVC's `/fp:precise` does not contract across statements. The test "Affine at run time equals the compile-time result" pins it. |
| Non-ASCII literals | None in sources (degree signs are UTF-8 byte escapes), so MSVC needs no `/utf-8`. |
| `long double` | Is `double` on MSVC; the `checked_time` tests pass with that substitution. |

### 1.2 Probe results

`tests/core/test_toolchain_probe{,_constexpr}.cpp` use each gated feature once; every
test named `probe: ...` SKIPs where the standard library lacks the feature and must be
read on a new platform before anything is unguarded.

GCC 14.2 and Clang 20.1, both with libstdc++ 14 (the Linux dev image):

| Feature | GCC 14.2 | Clang 20.1 |
|---|---|---|
| `ranges::fold_left`, `contains`, `to`, `views::zip`, `chunk_by`, `repeat`, `views::enumerate` | yes | yes |
| constexpr integer `from_chars`, constexpr `<chrono>` calendar, `expected` monadic ops | yes | yes |
| constexpr `std::isfinite` | yes | yes |
| constexpr `std::fabs`, `std::llround` | yes | **no** |
| `std::format` of `sys_time<ms>` (`{:%FT%T}Z`), `stop_token`, floating `from_chars` | yes | yes |

libc++ (probed with `<version>` macros, `-std=c++23`; the `dev-libcxx` preset builds
with 18):

| Feature | libc++ 18 | 19 | 20 | Consequence |
|---|---|---|---|---|
| `__cpp_lib_variant` | 202102 | 202102 | 202106 | the gate for constexpr `variant<string>` |
| constexpr `variant` holding `std::string` (tested) | no | yes | yes | 19 works despite the macro; the gate stays on the macro |
| `__cpp_lib_jthread` / `std::stop_token` | experimental only | experimental only | yes | probes SKIP |
| `__cpp_lib_ranges_fold`, `_enumerate`, `_join_with`, `_slide` | no | no | no | the macro is absent because `fold_left_first` is missing; `fold_left` itself is there (probed); the others are not used |
| `views::zip` (and writes through it), `chunk_by`, `repeat`, `ranges::contains`, `ranges::to` | yes | yes | yes | used; `zip` has no macro in libc++ |
| `__cpp_lib_to_chars` (floating) | no | no | no | `strtod_l` path |
| `__cpp_lib_format` | no | 202110 | 202110 | `{:%FT%T}` of `sys_time` compiles in 18 anyway |
| `__cpp_lib_constexpr_charconv`, `__cpp_lib_expected` | yes | yes | yes | |

Both GCC and Clang reject a floating-point operation that overflows or produces NaN in a
constant expression (GCC for `inf - inf` and `1e308 * 1000`, Clang also for `NaN * 1.0`).
Hence `detail::is_finite`, `is_nan` and `magnitude` use `std::bit_cast` (exact,
branchless; `magnitude(-0.0)` is `+0.0`), `round_half_away` truncates and then looks at
the fraction (precondition: finite and `|v| < 2^62`), and `checked_time` bounds the value
*before* multiplying. Constexpr tests cannot build a NaN `Sample`; NaN tests are runtime
tests, and a negative NaN is built from bits.

### 1.3 Platforms and stand-ins

- CI (`.github/workflows/ci.yml`): `ubuntu-24.04` with GCC 14 (build-test, sanitizers,
  coverage, format-compliance), Clang 20 (fuzz, clang-tidy) and libc++ 18 (`libcxx`);
  `macos-15` with Xcode 16.4 pinned (Apple Clang 17, whose libc++ tracks LLVM 19: the
  oldest toolchain supported, decision 46); `windows-2022` with
  MSVC. The macOS deployment target is 14.0: every gap above is header-only, so no
  feature in use needs a newer OS.
- `dev-libcxx` (Clang + libc++ 18 on Linux) is the stand-in for Apple Clang and is a
  blocking CI job; it is the only place the libc++ gaps show before the macOS job.
- `dev-msvc-xwin` (clang-cl against the real MSVC STL, UCRT and SDK, tests under Wine) is
  the stand-in for Windows; what it does and does not catch is in `tools/dev/README.md`.
- macOS CI findings: Apple Clang 16 lacks `-Wmissing-designated-field-initializers`, so a
  compile-fail case that needs a diagnostic carries `// requires-diagnostic: <name>` and
  `tests/cmake/compile_fail/run.cmake` first compiles a probe of that kind (Apple Clang
  skips the case, printed `SKIPPED`; any other compiler that compiles the probe fails the
  test). APFS refuses file names that are not valid UTF-8 (`EILSEQ`), so the `nc_path`
  POSIX round trip accepts a clean refusal there.

### 1.4 Not verified

- **Windows (never run; only the clang-cl cross-check):** every `_WIN32` branch in io
  (`CreateFileW` reads, `FlushFileBuffers`, `MoveFileExW` and its retry, `_wfopen`,
  `_create_locale` / `_strtod_l`, the file identity by volume serial and file index,
  `nc_path` to the active code page, the 8.3 fallback and `unrepresentable_path`,
  `read_file_prefix`); long and non-ASCII paths through netCDF-C (the path tests `WARN`
  instead of failing until a Windows run shows the outcome); `de-DE` as the locale name
  of the `parse_double` locale test; `cl`'s `/W4 /WX` diagnostics that clang-cl lacks
  (C4702, C4458, C4996), `[[msvc::lifetimebound]]`, the `template <double V>` detection
  in the constexpr probe, hex-float literals; the global `operator new` replacement of
  `tests/io/test_adcirc_allocation.cpp`; `core_compile_fail_checks` is skipped on MSVC.
- **macOS:** only the CI run; `F_FULLFSYNC` and its fallback rule, `<xlocale.h>`; ld64
  has no `--wrap`, so the netCDF open/close count, close-failure, sync-failure and
  `remove` tests skip there; `std::jthread` on Xcode 16's libc++ (the thread test uses
  `std::thread`).
- Durability under power loss is untestable (only the sequence and the failure handling
  are); the read races of `read_text_file`; a real `ENOSPC` (only the injected code and
  the stream-failed fallback); `NC3_close`'s sync-error path (no classic writer exists to
  provoke it).
- The measurements of §5.3, §5.4 and §5.9: one shared host, warm page cache, one ext4
  file system; cold cache, network file systems, deflate levels other than 1 and float
  data were not measured.
- The structure fuzzer (§7.5) is a sampler, not a proof.

---

## 2. `mov::core`

Headers are in `src/core/include/mov/core/`, namespace `mov::core`. Every value type is
regular and nothrow-movable (§7.1). Views into owned storage are `const&`-qualified with
the `const&&` overload deleted: with only `&& = delete`, a const rvalue still binds to
`const&` and dangles. A `requires` expression outside a template is ill-formed, not
false, when it names a deleted function, so tests wrap such checks in concepts.

**`detail::` is the fence.** Names in `mov::core::detail` are not API even when a public
header must declare them; the `core_detail_fence` test rejects any other layer naming one.
Helpers other layers need are public (`ascii.hpp`, `utf8.hpp`, `overloaded.hpp`,
`cancelled.hpp`), and so are the named algorithms every layer reuses: `traverse.hpp` (map
to `expected` or `optional`, first failure wins; plan decision 47), `enum_table.hpp`
(`indexed_by_enumerator`, the static_assert beside a table read by enumerator),
`joined.hpp` (`joined` / `append_joined`, join with a separator, optionally through an
emitter), `total_size.hpp`, `to_vector.hpp`, `filter_map.hpp` (map to `optional`: `filter_map`
keeps what is there, `find_map` the first of it), `gather.hpp` (the elements at a list of indices, in its order),
`ascii::next_word`, `ascii::collapsed`, `ascii::decode_decimal` and `utf8_decode`.
**One passkey:** `detail::CoreKey` (`detail/core_key.hpp`). Only `detail::CoreAccess` can make one, and
`CoreAccess` is defined in `src/core/core_access.hpp`, which is on no other layer's
include path. Every member that bypasses a class's own checks takes a `const CoreKey&`:
the `TimeSeries` constructor from parts whose invariant the caller established (asserted
in debug builds), `TimeSeries::transform_samples`, `SeriesMeta::rewrite_unit` /
`rewrite_datum`, `StationTable::rewrite_column_unit` / `transform_column`. The keyed
members are inline and exercised only through the public operations (`series`, the vector
series, `slice`, `shift_time`, `residual`, `convert`, `scale_offset`, `shift`);
`transform_samples` is used by nothing in core and is untested.

### 2.1 Time — `time.hpp`

`Time` is `sys_time<milliseconds>`, UTC; `max_abs_time_ms = 2^53 − 1` is the file bound
(SN §7). `TimeRange::make(begin, end)` is half-open with no default; `ValidRange::make`
takes the aggregate `Bounds{.first, .last}` so the two optionals cannot be swapped
(`first == last` is one valid day; the default is unknown and ongoing).

`checked_time(value, std::chrono::milliseconds unit, Time epoch)` is two constrained
templates (`std::floating_point`, and `std::integral` but not `bool`), so no argument
type is ambiguous (tested with `int`, `long long`, `int32_t`, `uint32_t`, `uint64_t`,
`size_t`, `float`, `long double`). Integers use `cmp_less` / `cmp_greater`, so an unsigned
value above `INT64_MAX` is rejected, not wrapped; `float` and `long double` are bounded in
their own type before narrowing; `unit < 1 ms` is `nullopt`; the epoch itself is not
bounded, only the result. For an integral double with `|v| < 2^53` both paths agree (a
constexpr grid test and the `fuzz_checked_time` reference law).

`parse_utc_datetime` is strict (four-digit year, two-digit fields, a 1–3 digit fraction
in milliseconds, no leap second, no whitespace, no offsets); `DateTimeError::column` is
the 0-based offset of the first bad character, the text size when truncated, or the start
of the field whose value is out of range (`2005-02-30` gives 8). It replaces v4's
local-time parse of the ADCIRC cold start (N5).

Two siblings share its cursor and its one fraction parser (Phase 3 P3): `parse_date`
reads exactly `yyyy-mm-dd` (a calendar day, the USGS daily values), and
`parse_rfc3339` reads RFC 3339 §5.6 (`T` or `t`, seconds required, 1–9 fraction digits
truncated to milliseconds, `Z`/`z` or a required `±hh:mm` offset that is subtracted), the
USGS Water Data API's instants. Both report the same `DateTimeError`.

### 2.2 Units — `units.hpp` (D13)

Factors to SI (`detail::*_factors`, indexed by enumerator): ft 0.3048, in 0.0254,
mi 1609.344, nmi 1852, kt 1852/3600, mph 1609.344/3600, km/h 1000/3600, hPa = mb = 100,
mH2O 9806.65 (v4 used 9806.38: a documented non-goal), ft3/s 0.028316846592, mS/cm 0.1
and uS/cm 1e-4 (S/m; NOAA CO-OPS reports conductivity in mS/cm, added in Phase 3 P2).
`Measure<U>` stores SI, has no raw-number constructor, orders by `std::partial_ordering`
and offers exactly `+ − * /`, unary `+ −`, `Measure/Measure -> double`. Temperatures are a
`Unit` alternative only (C6); their conversion is affine through a Celsius hub with exact
constants.

`parse_unit` spelling table (pinned by test; symbols are case-sensitive, words match any
case):

| Unit | Accepted spellings |
|---|---|
| metre | `m`, `meter(s)`, `metre(s)` |
| foot, inch | `ft`, `foot`, `feet`; `in`, `inch(es)` |
| other lengths | `km`, `kilometer(s)`, `kilometre(s)`; `mi`, `mile(s)`; `nmi`, `nautical_mile(s)` |
| m/s, ft/s | `m/s`, `m s-1`; `ft/s`, `ft s-1` |
| knot | `kn`, `kt`, `knot(s)` |
| other speeds | `mph`, `mile hour-1`; `km/h`, `kph`, `km h-1`, `km hour-1` |
| pressure | `Pa`; `hPa`; `mb`, `mbar`, `millibar(s)`; `mH2O`, `m H2O` |
| discharge | `m3/s`, `m3 s-1`; `ft3/s`, `ft3 s-1`, `cfs` |
| conductivity | `S/m`, `S m-1`; `mS/cm`, `mS cm-1`; `uS/cm`, `uS cm-1` |
| °C | `degC`, `deg C`, `C`, `celsius`, `degree_C`, `degree_celsius`, `°C` |
| °F | `degF`, `deg F`, `F`, `fahrenheit`, `degree_F`, `degree_fahrenheit`, `°F` |
| K | `K`, `kelvin`, `degK`, `degree_K` |

Laws (tested and fuzzed): `parse_unit(symbol(u)) == u` and `parse_unit(udunits(u)) == u`
for every family enumerator. Text is trimmed and inner white-space runs collapse to one
space; `Mb`, `PA` and `c` are therefore `OtherUnit`s. The display symbol for knots is
`kt`; temperatures print as `°C` / `°F` (UTF-8 bytes). `udunits(meter_of_water)` is
`m H2O`, which was not checked against a UDUNITS table (plan §6, open items).

`OtherUnit` is built only by `parse_unit` through the passkey `detail::UnitKey` (its only
friend is `detail::UnitFactory` in `units.cpp`). Aliases canonicalize: `%` → `percent`;
`deg`, `degT`, `degrees`, `degrees_true` → `degree`; `sec` → `s`; `PSU` (any case) → `1`
(practical salinity is dimensionless). `degree()` is a function
because an `OtherUnit` holds a `std::string`. `symbol` and `udunits` have a constexpr
overload per enumerator and for `const Unit&` (deleted for `Unit&&`: the view points into
the variant); the name tables are `static_assert`ed against the enums and
`variant_size_v<Unit>`, and the noexcept lookups use `get_if`, not `visit`.
`conversion(A, B)` for enumerators of different families is a deleted overload (a compile
error); the runtime `conversion(const Unit&, const Unit&)` is identity for equal
`OtherUnit`s and `IncompatibleUnits` otherwise. Whether an `OtherUnit` is one the
registry itself uses is `is_canonical_other` (§2.5); readers warn `unrecognized_unit`
for any other.

### 2.3 Geography — `geo.hpp`

`LatLon` and `Xy` have **no default member values**: a designated initializer that leaves
a field out is a `-Werror` compile error on GCC and Clang. `tests/cmake/compile_fail/`
(`core_compile_fail_checks`) asserts that, plus swapped designators and unit-family
mixing, each with an accepted twin. `Location::make` checks non-finite, then latitude
(`[-90, 90]`), then longitude (`[-180, 360]` → `(-180, 180]`). `Epsg::make` requires
`code > 0` and there is no default (B10). `NativePoint::make(Xy, Epsg)` rejects
non-finite coordinates.

### 2.4 Samples — `sample.hpp`

`Sample` is 16 B (`static_assert`); with its time a sample costs 24 B, the same as
`optional<double>`, less than a separate dry mask (25 B), and with no illegal state.
Model files are read by selection (§5.4–5.5), so the overhead stays bounded. `combine`
requires `op` to return exactly `double` (a `float` or `int` result is a compile error)
and is `noexcept` iff `op` is.

### 2.5 Quantities — `quantity.hpp` (SN §6)

The registry is SN §6 plus the last enumerator **`difference`**: token `difference`, long
name "Difference", no CF `standard_name`, no fixed unit (it takes its operands') and not
`datum_applicable`. `QuantityInfo::standard_name` and `canonical_unit` are therefore
empty for it; `canonical_unit(Quantity)` returns `optional<Unit>` (nullopt for
`difference`); `is_canonical_other` is derived from the registry (no second list) and
ignores empty units. Readers and writers must not assume a registry quantity has a
standard name or a canonical unit.

`GenericQuantity::parse({.token, .standard_name})` takes the aggregate `Spec`. `==`
compares both members, so two quantities with one token and different standard names are
different values that name the same variable; anything that must be unique per variable
(the `StationTable` schema) keys on `token()`. There is no length cap.
`quantity_for_standard_name(name, after)` finds the two water levels in registry order
(observed first). `token(const QuantityId&)` has a deleted `&&` overload (the view points
into a `GenericQuantity`). `axis_quantity` gives the quantity whose chart axis another is
drawn on (chart-design.md §5.6); it is not the residual's pairing rule (§2.10).

`datum_applicable` is true of the two water levels and of every generic quantity but those of
`detail::datum_free_tokens`: USGS parameters whose description in the official parameter-codes
collection is not a height. The rule is by token, so a series read back from a file has the same
answer as one just fetched. A listed quantity cannot be given a datum (`assume_datum` returns
`not_applicable`), and its residual does not need one. The speed that core derives from a
current's components (§2.9) is the one other token with that answer.

`is_direction` is true of the registry's quantities in degrees and of a generic one whose CF
standard name has the word `direction`: values with no highest, lowest or arithmetic mean.

### 2.6 Series metadata — `meta.hpp` (C3)

`SeriesMeta::Fields` is `{quantity, label, unit}` and `make` is total; the datum has one
checked entry point, `assume_datum` (`already_set`, then `not_applicable`). `assume_unit`
is `already_set` whenever a unit is engaged, even the same one. `rewrite_unit` and
`rewrite_datum` (keyed) serve `convert` and `shift`; `rewrite_datum` returns
`optional<DatumRewrite{from, meta}>` so the old datum and the new metadata come as one
fact.

### 2.7 Time series — `timeseries.hpp`

`make` reports `LengthMismatch{times, samples}`, then the first `TimeNotIncreasing{index}`;
`detail::first_not_increasing` is behind every strictly-increasing check of the core.
`make` does not bound times to ±2^53 ms; `StationTable::make` does (the file bound). A
series offers `with_samples` (same axis, O(1) check, for derived series outside core),
`into_parts` (to move the vectors into a table) and `assume_*` in `const&` and `&&`
forms (the `const&` copies only on success).

`normalize(rows, meta)` is total: the fast path (`adjacent_find` of a non-increase) takes
the rows as they are; otherwise it counts descents, `stable_sort`s only if there is one,
keeps the first of each run of equal times and counts `duplicates_dropped` and
`conflicting_duplicates` (dropped rows whose sample differs). `normalizing_order(times,
differs)` is the same rule on indices, for records of several samples (the ADCIRC ASCII
hot-start overlap, §5.3), and `normalize` is written on top of it.

### 2.8 Stations and the station table — `station.hpp`, `station_table.hpp`

- `DataSource` tokens are `{source, token}` rows, `static_assert`ed in enumerator
  order; the seven tokens are pinned by a test.
- `StationText` (well-formed UTF-8 without NUL, may be empty) and `StationKey`
  (non-empty `StationText`) are constexpr, ordered, built only by `make`, and used by
  `FileStation{StationKey id; StationText name; ...}`. The error enumerators name the
  violated property; the field is known to the caller. Lenient sources clean the bytes
  first (`io::detail::replace_invalid_utf8`). Both `make`s use explicit branches: GCC 14
  cannot constant-evaluate `expected::transform` on a small `std::string`.
- `Provider` requires `source`, `canonical(string_view) -> string` and `valid_id`.
  `StationId<P>::make` trims, canonicalizes, validates the grammar, then builds the
  `StationKey` it holds (`key()`). Grammars: CO-OPS `^[0-9]{7}$`; USGS
  `^[A-Z0-9]+-[A-Za-z0-9]+$` with the agency prefix upper-cased (`usgs-07374000` →
  `USGS-07374000`); NDBC `^[A-Z0-9]{4,7}$` upper-cased (plan decision 38); harmonics
  stations non-empty UTF-8 of at most 255 bytes without control characters (the harmonics
  reader narrows it). `StationId` keeps `<=>`: ids are ordered map keys and sorted lists.
- `StationSelection` stores its `station_count()`, part of `==`; `applies_to(n)` is an
  O(1) `selection_mismatch` check; an empty selection is valid; `out_of_range` is
  reported before `duplicate_index`.
- `StationTable::make(variables, axes, stations)` takes variable-major input
  (`Variable{meta, per_station}`, `StationRow{station, axis}`); storage is
  `[column][station]`. `TableError = variant<SchemaError{code, column},
  StationError{station, fault}>` with `SchemaErrc {duplicate_quantity,
  station_count_mismatch}` (keyed on token) and `StationFault = variant<
  DuplicateStationId, AxisOutOfRange, TimeOutOfRange{index}, TimeNotIncreasing{index},
  ColumnLengthMismatch{column}, SchemaMismatch>`. The text errors of earlier drafts are
  gone: the types rule them out. Check order: each variable (duplicate token, then
  station count), then each station (duplicate id, axis index, the first axis element out
  of range or not increasing, column lengths); an axis error names the first station
  using the axis; unused axes are dropped and the pool renumbered. Equality is by value,
  however the axes are pooled.
- `from_series(schema, series)` moves the series in through `into_parts`; a meta that
  differs from the schema is `SchemaMismatch`; the conversion is partial, because a
  `TimeSeries` may hold times beyond ±2^53 ms (`TimeOutOfRange`). `single_axis`
  short-circuits on a shared pooled axis: 1000 stations on one pooled axis of 100000
  times took 41 ms per call before, about 1 µs after (release build).
- `detail::is_valid_utf8` (`utf8.hpp`) is strict per Unicode table 3-7: no overlongs,
  surrogates or code points above U+10FFFF.

### 2.9 Vector series — `vector_series.hpp`

`VectorSeries::make` accepts the registered pairs only, `(current_u, current_v)` and
`(wind_u, wind_v)` in that order; `assume_components(u, v)` is the visibly named way to
pair two generic series and refuses registry quantities. Both check the pair, then the
times, then the unit (`unit_unknown`, then `units_differ`); datums are not compared (no
derived series carries one). The series stores what `make` proved: `kind()` and
`unit()`. `vector_series(table, StationIndex, ColumnIndex, ColumnIndex)` goes through
`make`; indices out of range are a precondition, as for the table accessors.

Derived metadata (the datum is always `nullopt`; the "stem" is `wind` or `current` for
the registered pairs, otherwise the trimmed `u` label without a trailing `u`/`U`/`x`/`X`
and separator, or `vector` when nothing is left):

| Result | Quantity | Unit | Label |
|---|---|---|---|
| `magnitude` of a wind pair | `wind_speed` | component unit | `"wind speed"` |
| `magnitude` of other pairs | `GenericQuantity::value()` | component unit | `"<stem> speed"` |
| `cartesian_direction` | `GenericQuantity::value()` (**never** `wind_direction`, which is meteorological "from") | `degree()` | `"<stem> direction (cartesian: degrees counter-clockwise from east, toward)"` |
| `magnitude3` | `GenericQuantity::value()` | horizontal unit | `"3D <stem> speed"` |

`cartesian_direction` is `atan2(v, u)` with an exact `-π` made `π` before the conversion
to degrees; a zero vector is `Missing`. `magnitude3(horizontal, w)` is `std::hypot` of
three (pinned with 2, 3, 6 → 7) with its own `VerticalErrc`.

**What follows from a table's columns — `vector_columns.hpp`.** `derived_columns(table)` lists the
speed and direction of a table's wind and the speed of its current, by their metadata and without
reading a sample; `derive(table, station, column)` computes one at one station. The header has the
rules and the pairs. Beside `VectorSeries`:

- Nothing is added to the table: files and sessions hold no derived quantity
  (`docs/station-netcdf.md` §6).
- The results are the gauges' quantities, so that a run's wind can be compared with a gauge's:
  `wind_speed`, and `wind_direction`, which is meteorological. A current's speed has no registry
  quantity: it gets the generic token `current_speed` with CF's name `sea_water_speed`, and is not
  `datum_applicable`.
- Components in two units of speed are converted to u's, where `VectorSeries::make` refuses
  them: the quantities are known here. Any other unit, or none, gives nothing.
- The kernels are shared (`src/core/vector_math.hpp`). A test holds the results to `magnitude`
  and `cartesian_direction`.

### 2.10 Series operations — `series_ops.hpp`

- **`Bucket` / `ValueSummary` (one fact, one optional).** A `Bucket` is `{missing, dry,
  optional<ValueSummary>}`; the summary exists only once there is a value and holds
  `count`, `min`, `max` (first of equal), `first`, `last` and the sum. `+` joins the
  optionals with `detail::join_optional`; ties keep the left operand (`ranges::min` /
  `max` return their first argument), `first` is the left operand's and `last` the
  right's, so identity and associativity are exact on dyadic data. **The sum is carried
  as Σ v·2^-64** (an exact scaling): a merge can neither overflow nor make a NaN
  (`1e308 + 1e308 − 1e308 − 1e308` is exactly 0 in every grouping), `mean()` is finite
  for any finite values and bit-identical to `sum / n` wherever the plain left-fold sum
  is finite; `sum()` is infinite when the true sum is out of range; values below about
  1e-288 in magnitude lose bits. `Bucket::of` is not `noexcept` (`Sample::visit` is
  `std::visit`); `operator+` is.
- `summarize(span<const Time>, span<const Sample>)` is the one ordered left fold, and
  `index_window(times, range)` the two `lower_bound`s: a pixel column summarizes a
  sub-span with no copy. `slice` is `index_window` plus a copy (the rvalue overload
  erases in place).
- `QuickStats` is `{missing, dry, optional<ValueStats{count, min, max, mean}>}`;
  `values()` is `stats ? count : 0`, so "no stats but some values" cannot be written.
  `extent` is nullopt iff the series is empty; `join` of extents is an exact semilattice
  (any grouping), so the many-series overload may use `transform_reduce`.
- `merged_times(axes)` is the union of a few strictly increasing axes, a left fold of
  `set_union`: the time axis of a table of series (`io`'s export, the chart's table).
- **`residual`** (EX #3) has its own `ResidualErrc`, in check order: `quantities_differ`
  (allowed: equal quantities, a generic pair with one token, or `water_level` observed
  with `water_level_prediction` predicted, in that order; the registry has no other such
  pair), `unit_unknown`, `units_differ` (no silent conversion), `temperature_difference`,
  then, when `datum_applicable`, `datum_unknown` and `datums_differ`. The output is the
  `difference` quantity, the common unit, no datum, label `<obs> U+2212 <pred>`; a
  residual can feed a residual (two differences are the same quantity), cannot be given a
  datum and cannot be shifted. Equal times only; no common time gives an empty series,
  not an error.
- `scale_offset` takes a `Calibration` (total `make({.scale, .offset})` rejecting NaN and
  infinities; the default is the identity), not an `Affine`: the metadata is unchanged
  because a calibration is not a unit conversion (recording it in the label was
  considered and left out; the caller can `with_label`).
- `shift_time` is limited only by 64-bit overflow; `shift_time(s, 0ms) == s` for every
  legal series. The first overflowing index is found without a scan: for `dt < 0` only a
  prefix can underflow (the front decides) and for `dt > 0` only a suffix can overflow
  (`partition_point`). Nothing changes on error.
- **One mapping path.** `detail::mapped(TimeSeries, Affine)` (`src/core/series_rebuild.hpp`,
  private) maps the values and recognizes the identity `Affine` once (the samples are
  untouched, so `-0.0` keeps its sign); `convert`, `scale_offset` and `shift` all go
  through it and the keyed constructor. A result that is not finite becomes `Missing`
  with **no warning** (decision: Missing is the answer). `convert` to an equal unit
  returns the series unchanged (equal `OtherUnit`s too); the table overload takes a
  `ColumnIndex` and skips `transform_column` for the identity.

**What the user sets of a file's series** is `SeriesSettings` (`series_settings.hpp`;
`phase6-design.md` §2.2): a statement and a shift for each column, and a time shift. `make` takes them
only if they fit the table's schema and names the column at fault, so `adjusted` has nothing left to
refuse but an overflow of the time. The application's layers and the session files (§5.11) hold this
one type.

**Chart decimation** is `view`'s, not core's: `view::decimate` over `view::ColumnGrid` and a
min/max index of the packed values (`docs/chart-design.md` §5.1 to §5.3):

- The columns' edges are absolute multiples of the column duration, not divisions of the
  window, so a pan keeps every column.
- There is no `Bucket` per column. A `Bucket` fold costs about 38 ns a sample against 2 ns for
  a min/max loop, so `summarize` and `index_window` are the tests' reference instead.
- A column with `has_gap()` does not end the line. The line breaks at the runs' ends, a gap
  shorter than a column is joined, and a series draws at most 256 polylines.
- Autoscale takes `view::visible_range`, one index query over the window, not a fold of the
  columns.

### 2.11 Datums — `datum.hpp`, `datum_shift.hpp` (D18)

`VerticalDatum` has thirteen enumerators: the SN §10.2 tokens plus `mtl`, `igld85` and
`stnd`, then the tidal datums of harmonics files, `hat`, `lat` and `dtl` (WP H2,
`docs/harmonics-engine.md` §2.7); the core enum is authoritative, and `DatumTable` has a
slot for each but MSL. `Enumerators<VerticalDatum>` makes it a `DenseEnum` for `EnumSet`.
`parse_vertical_datum` returns `expected<optional<VerticalDatum>, UnknownDatum>`: `""`,
white space and `none` (any case) are an engaged nullopt (no datum); the tokens and the
aliases `NAVD`, `NGVD`, `IGLD` match any case with surrounding ASCII white space ignored;
anything else is `UnknownDatum{.text}`, the trimmed text as a **view of the argument**.

`DatumTable::from_heights(reference, rows)` takes heights **above the reference**; the
reference is preset to 0, so a row restating it must be 0 (else
`ConflictingHeight{reference}`); the first conflicting or non-finite row in input order is
reported; unless the reference is MSL an MSL row is required (`MissingMsl`, also for empty
rows); rebasing on MSL that overflows is `NonFiniteHeight{datum}`. Known gap: `offset(a,
b)` is a plain subtraction, so heights near ±1e308 m could give an infinite `Length`; not
worth an error type. F12 (`tests/fixtures/core/datum/offsets.csv`): the legacy CSV
columns are *offsets* (the value to add to the pivot-datum series), which are the negated
heights above the pivot; the fixture carries heights and `test_datum.cpp` checks the
arithmetic.

`shift(series, to, table)`: `ShiftError = variant<UnknownUnit, NotALengthSeries,
UnknownSourceDatum, MissingOffset>`, in the pinned check order of the header; the offset
is `h[from] − h[to]` in meters, converted to the series' unit with `Length::as` and
added (a level at MSL expressed in MLLW at The Battery gains +0.77527 m, pinned against
the F12 rows). The rewritten metadata is computed before the `from == to` test: one
metadata copy on the identity path, in exchange for reading `from` and the new metadata
from one fact. A `DatumTable` that carries its station is deferred (§9.3).

`rebase(series, by, onto)` is the same move by an offset the user states (a layer "put on
another datum", `docs/phase6-design.md` §2.1): `by`, a `Length`, is the height of the series'
own datum above `onto` and is added to every value. `RebaseError = variant<UnknownUnit,
NotALengthSeries, UnknownSourceDatum, NonFiniteOffset>`, in that order; the first three are
`shift`'s, checked in one place. Onto the series' own datum it still moves the values, where
`shift` returns the series as it is.

### 2.12 Core error inventory

| Function family | Error (narrow) |
|---|---|
| `TimeRange`, `ValidRange`, `Location`, `Epsg`, `NativePoint`, `StationSelection`, `parse_utc_datetime` | own `enum class` / `DateTimeError` |
| `parse_vertical_datum` | `UnknownDatum` (nullopt in the value means no datum) |
| `StationText`, `StationKey`, `StationId` | `StationTextError`, `StationKeyError`, `StationIdError` |
| `SeriesMeta::assume_unit` / `assume_datum` | `AssumeUnitError`, `AssumeDatumError` |
| `TimeSeries::make` / `with_samples` | `ConstructionError` / `LengthMismatch` |
| `VectorSeries`, `vector_series` | `VectorErrc` |
| `magnitude3` | `VerticalErrc` |
| `residual` | `ResidualErrc` |
| `conversion` | `IncompatibleUnits` |
| `convert` | `UnitError` |
| `shift_time` | `TimeOverflow` |
| `DatumTable::from_heights` / `offset` | `DatumTableError` / `MissingOffset` |
| `shift` | `ShiftError` |
| `rebase` | `RebaseError` |
| `StationTable::make` / `from_series` | `TableError` |
| `checked_elevation`, `model_value` | `ElevationError` |
| `ErrorClasses::make` | `ClassBreaksError` |
| `hwm_stats` | `HwmStatsError` |
| `comparable`, `ObsVsModel::make` | `ComparisonErrc` |
| `matched` / `skill` | `MatchError` / `NonFiniteMoments` |
| `peaks` | none: a peak that is not given is a `PeakWithheld`, a result |
| `ground_box`, `nearest_on_ground` | none (nullopt for a negative radius, or nothing near) |
| `DayRange::make` | `DayRangeError` |
| `WindowSpan::make` | none (nullopt below 1 ms) |
| `usgs::ParameterCode`, `StatisticId`, `TimeSeriesId` `make` | `usgs::CodeError` |
| `offered` | `coops::NotOffered`, `usgs::NotOffered` |
| `usgs::SeriesSet::make` / `resolve` | `usgs::DuplicateSeriesId` / `usgs::ResolveError` |
| `usgs::Sublocation::make` | `usgs::SublocationError` |
| `DailySeries::make` | `ConstructionError` |
| `unit_in`, `convert(TimeSeries, UnitSystem)` | `UnitError` |
| `convert(DailySeries, …)` | `DailyUnitError` (`UnitError`'s alternatives and `StatisticNotConvertible`) |
| `range_at` / `make_request` | `RangeOutOfBounds`; `make_request`: CO-OPS and USGS `RequestProblem` (`RangeOutOfBounds` or the provider's `NotOffered`), NDBC `RangeOutOfBounds`; `to_query_problem` widens each to `QueryProblem` |
| `PropertySchema::make` / `format_point_features` | `PropertySchemaError` / `ValueOutsideSchema` |
| `parse_station_type` | `StationTypeTokenError` |
| `MercatorPoint::make`, `MercatorDistance::in_world_widths`, `MercatorBox::make` / `of_view` | `MercatorError`, `MercatorDistanceError`, `MercatorBoxError` |
| `PointIndex::build` past 2³² − 1 points | throws `std::length_error`: a resource limit, like a vector past its `max_size`, not a domain error and not a precedent for throwing |

Errors carry no text; `core` and `io` have no `describe`. The English sentences of
io's and fetch's errors and warnings live in one Qt-free place, `fetch/describe.hpp`,
shared by both edges: `providers` re-exports it for the app, and the CLI adds only its
stable tokens, the file a message is about and its option hints (`src/cli/describe.cpp`).
The core errors above are described at the edge that meets them.

### 2.13 Provider vocabulary — `windows.hpp`, `enum_set.hpp`, `required.hpp`, `provider/`, `daily_series.hpp` (Phase 3 P1)

What a provider request can say, as core values, so io's targets and parsers and fetch's
planner can name it below Qt (`docs/providers-design.md` §3, PD below; its §3.7 lists
what changed from the design and the review round). Every combination the APIs refuse
is unrepresentable rather than checked.

- **Windows.** `WindowSpan` is a positive duration: `make(ms)` gives nullopt below
  1 ms, and `of<Count, Duration>()` builds a constant, computed in int64 milliseconds
  (not in `Duration`'s rep, which is 32 bits for `days` on MSVC and libc++) and
  rejected at compile time unless positive and in range; it is a template, not
  `consteval`, to stay clear of MSVC 19.44's consteval defects. `split(r, span)`
  returns `Windows`, a view of the windows computed on demand: three integers and a
  count, trivially copyable, constexpr, random access, `std::ranges::to`-able; the
  count is `ceil(length / span)` in uint64, exact for the whole `[INT64_MIN,
  INT64_MAX)` line, and nothing is allocated, so nothing can throw (a 1 ms split of the
  whole line is 2^64 − 1 windows, counted and indexed in a `STATIC_REQUIRE`). Window
  `i` is computed from the first bound and the step in unsigned arithmetic.
  `static_assert(sizeof(size_t) >= 8)` guards the `size()` conversion. `aligned(r,
  grain)` floors the begin and ceils the end toward minus and plus infinity; nullopt
  means only that a widened bound would leave the int64 line. The S8 law
  (`split(aligned(r, 1 min), 31 d)` windows begin and end on minutes) is a
  `STATIC_REQUIRE`; the laws of both functions are also checked over seeded random
  ranges and by `fuzz_split`.
- **`DayRange`** is half-open local calendar days `[first, end)` with `first < end` and
  no default, over `std::chrono::local_days`: a daily value belongs to the station's
  day, not to an instant (D34), and core has no instant→day conversion (the CLI parses
  `YYYY-MM-DD` to days). Every day lies in `[earliest_day, latest_day]`, the days
  `std::chrono::year` names (−32767-01-01 to 32767-12-31): `out_of_range` then means the
  same on every standard library, and `size()` fits a 32-bit `days::rep`.
- **`EnumSet<E>`** replaces the `std::vector`s of PD §3.3: a vector admits duplicates,
  and its `==` depends on the order in which a parser met the sensors. `E` must be a
  `DenseEnum`: `Enumerators<E>::values` (specialized next to the enum) lists 0, 1, …,
  N − 1 in order, checked by the concept, so the capacity is tied to the enum. A 64-bit
  mask: a monoid under `|` with the empty set as identity, `&` the intersection; a value
  outside the enumerators is asserted and never stored, so it cannot break `==`.
  `EnumSet::where(pred)` is the set of the enumerators that pass.
- **`Required<T>`** has no default constructor and converts implicitly from and to
  `T`: an aggregate member a designated initializer cannot leave out on any compiler
  (`-Wmissing-field-initializers` catches it only on some). Its comparisons are `T`'s,
  through the conversion; a comparison of its own would make `required == t`
  ambiguous.
- **CO-OPS** (`provider/coops.hpp`). `Product = variant<WaterLevel, Meteorological,
  AirGap>`, not default-constructible; only `WaterLevel` has a datum, `Required<Datum>`
  (the API requires one and has no neutral default), and `Meteorological::interval` is
  `Required` too. `AirGap` (a bridge's clearance, EX #1) has neither: the API ignores
  both, so it is its own alternative rather than a `Met` (Phase 3 P2's recordings), with
  6-minute limits and its own sensor flag `Capabilities<Coops>::air_gap`. `LevelKind` is
  observed (`Observed`: 6-minute, 1-minute, hourly), predicted (`PredictionInterval`, no
  `hilo` until EX #7) or `ObservedVsPredicted` on a `PairedGrid`; `observed(grid)` and
  `predicted(grid)` name the two halves. `coops::Datum` is the nine datums the data API
  accepts that core can name; one table, `static_assert`ed so that every datum finds its
  own row and no core datum appears twice, gives `to_vertical`, `from_vertical` (nullopt
  for NGVD29, D32) and the wire token (`NAVD`, `IGLD`). `max_window` returns a
  `WindowSpan` per alternative (1-minute 4 d, 6-minute 31 d, hourly and every prediction
  interval 365 d, a paired product the smaller half, met by its interval, air gap 31 d);
  `shape` names the result's form. The `(name, interval) → Product` rule table and
  `WindComponent` are the CLI's spelling (PD §9.1; `mov/cli/coops_products.hpp`,
  `mov/cli/network_command.hpp`).
- **USGS** (`provider/usgs.hpp`). `ParameterCode`, `StatisticId` (5 digits) and
  `TimeSeriesId` (32 lower-case hex) are distinct types over a `std::array<char, N>`:
  trivially copyable, ordered, built only by `make` with the one `CodeError`
  (`wrong_length`, `invalid_character`; no trimming, the server's text is exact).
  `StatisticId`'s constants are static functions, not namespace constants (a
  namespace-scope name a local could hide is MSVC's C4459). `collection_of` is the one
  rule "00011 is continuous, any other statistic daily". `Continuous` selects
  `ByParameter` (00011 by construction) or `ByTimeSeries` over a `TimeRange`; `Daily`
  selects `DailyByParameter` (with the statistic) or `ByTimeSeries` over a `DayRange`.
  `max_window` exists for `Continuous` only (1000 d): daily values have no window.
- **Resolution** (decision 37, rewritten in the P3 review). `SeriesInfo` is the one
  record of a site's series (id, parameter, statistic, parameter name, Primary flag,
  unit, advisory validity, `Sublocation` and USGS's `web_description`): the catalog row,
  the picker row and resolution's input (sean-parent Q9). USGS starts a new series id
  (an *epoch*) for the same parameter, statistic and sublocation from time to time and
  marks each Primary, and epochs may overlap (three Primary water-temperature epochs at
  USGS-01646500), so the old one-Primary rule is gone. A logical series is a
  `SeriesKey{parameter, statistic, optional<Sublocation>}`; `SeriesSet::make` keeps one
  invariant, unique ids (`DuplicateSeriesId`), and groups the Primary rows by key:
  `keys()` sorted, `epochs(key)` by validity begin (unknown first), then id.
  `Sublocation` is a strong type (non-empty UTF-8 text of at most 128 bytes, no control
  characters or surrounding space). `resolve(Continuous|Daily, const SeriesSet&)` is
  resolution's pure decision: by parameter, the key of the parameter, statistic (00011
  for continuous) and sublocation (none named: the group without a sublocation if the
  site has one, else its only group, else `AmbiguousSeries` with the candidate keys);
  then its Primary epochs that meet the request's range, each an `Epoch<C>` with its
  sub-range (the request within the validity, a day wider at each known end; validity
  is advisory). By id, that series alone over the whole range, in the request's
  collection. Failures are `ResolveError = variant<NoSeries, WrongCollection,
  AmbiguousSeries>`. `Resolved<C>` holds the key and the epochs in precedence order,
  the epoch begun last first: folded in that order by a left-biased union (`io::Part`,
  the daily union), the later epoch's rows win where epochs overlap, so the current
  record wins. `Epoch` and `Resolved` take core's `CoreKey`, so only `resolve` makes
  them, and `C` makes a continuous request and a daily series a type error.
  `map_default(site, parameter, statistic)` is the map's group: the one whose data reach
  latest (an epoch with a begin and no end is ongoing; then the later begin; then key
  order). The quantity is a function of the parameter (`registry_quantity`, eight rows
  since P3; else `quantity_of`'s generic `usgs_<code>`), never a field. `quantity_of`
  builds the generic quantity through a core passkey constructor of `GenericQuantity`,
  with a `static_assert` that no registry token starts with `usgs_`: no runtime
  fallback.
- **NDBC** (`provider/ndbc.hpp`): `StdMet{station, range}`, `FileKind`, an explicit
  `precedence(FileKind)` (historical 0 … realtime 3; the enumerator order is not the
  contract), a 1-minute grain.
- **Capabilities and `offered`** (`provider/capabilities.hpp`). `GaugeStation<P>` lost
  its `datums` member: a USGS or NDBC station has no datum table, and the default table
  ("knows only MSL") claimed knowledge it did not have. The CO-OPS table is
  `Capabilities<Coops>::datums` (`optional`), beside `datums_offered` (the datums.json
  names, which can differ from the table's rows). `predictions` is
  `coops::Predictions {none, hilo_only, any_interval}`, from CO-OPS's tide prediction
  station list: subordinate stations serve only high and low waters, and the station's
  `tidal` flag is true at met stations that have no predictions (PD §1.1, verified
  live). `Capabilities<Usgs>::series` is a `SeriesSet`; `Capabilities<Ndbc>` holds its
  catalog text as `StationText`. Each provider has its own `NotOffered`
  (`coops::NotOffered {product, interval, predictions, datum}`,
  `usgs::NotOffered {parameter, statistic, series}`). The CO-OPS `offered` is constexpr
  and checks the level kind (`product` when the station has no water level, `interval`
  when it lacks the series or has only high/low predictions, `predictions`), then the
  datum (`serves`: a station with an observed series serves STND, listed or not, and
  its listed datums; one without serves exactly its table's datums, or MSL alone when it
  has no table, because the data API refuses STND and the listed datums there); met needs
  the sensor. The USGS `offered` checks the parameter, then the statistic (00011 for
  continuous, a daily one for daily), or by id the series and then its collection. It
  answers for whatever set it is given: the station catalog holds only the D33 map
  series, the site metadata every series. Primary-ness is `resolve`'s question.
- **STND** stays one datum: `VerticalDatum::stnd` is a station's own local zero,
  whatever the agency calls it (the CO-OPS station datum, a USGS gage datum; SN §10.2's
  "station/gauge datum", and io's CF reader already maps "gage datum" to it). It means
  something only with its station: core never compares or shifts STND between stations
  (a `DatumTable` is one station's), so a token per agency would split one concept for
  no operation. The display name is the edge's, from the provider.
- **`DailySeries`** (D34): `local_days` strictly increasing, one sample per day,
  metadata and the statistic; `make` reuses `ConstructionError` (`LengthMismatch`, then
  `TimeNotIncreasing{index}` of the first day not after its predecessor), through the
  same `detail::first_not_increasing` as `TimeSeries` (now a template over any forward
  range of a totally ordered type), and the private constructor asserts the invariant
  as `TimeSeries`'s does. No default (a statistic has none). The `const&` views delete
  their `&&` overloads.
- **Compile-fail cases** (`tests/cmake/compile_fail/`): a datum on a met product, a
  water level without a datum, a raw duration given to `split`, a `TimeRange` as a daily
  request's days, a daily selector in a continuous request, each with the accepting
  twin `accept_provider_requests.cpp`.

---

### 2.14 Unit systems — `unit_system.hpp` (decision 42)

`UnitSystem` is `metric` or `english`: the units `metocean-data fetch --units` writes, and
later the GUI's display units. `units_of(system)` is a constexpr `SystemUnits`, one unit per
convertible family:

| Family | metric | english |
|---|---|---|
| length | m | ft |
| length, `visibility` (`distance`) | m | nmi |
| speed | m/s | kt |
| pressure | hPa | mb |
| temperature | °C | °F |
| discharge | m³/s | ft³/s |

Metric is the registry's canonical units (what station netCDF stores); English is NOAA
CO-OPS's `units=english` (v4's English) and USGS's cfs. Conductivity has no English unit,
and the units of no family (percent, degree, s, 1, foreign text) have nothing to become: a
system leaves both as they are.

`unit_in(system, quantity, from)` picks the unit; it is `UnknownUnit` for a series without
one and `IncompatibleUnits{from, canonical}` for a registry quantity (other than
`difference`) whose unit is not of its canonical unit's family (a water level in °C or in
`ft NGVD`, a humidity in m; the units of no family count as one family). The values move
only through `convert` (§2.10): `convert(TimeSeries, UnitSystem)` is `unit_in` then
`convert(TimeSeries, Unit)`.

`convert(DailySeries, Unit)` (`daily_series.hpp`) does the same for daily values, keeping
the days and the statistic. How a map applies depends on `statistic_scale(statistic)`, a
table: a `point` statistic (maximum, minimum, mean, mode, median, instantaneous value)
takes the whole affine map; a `spread` (sum, standard deviation) takes the scale but no
offset, since the offset of a sum or a spread is not the offset of the scale; any other
code (a variance, a skewness, ...) is `unknown` and takes only the identity, since core
cannot know how it scales. A map that is not allowed is `StatisticNotConvertible`. io's
station netCDF writer refuses the same (`on_unit_scale(CellMethod)`; a CLI test checks
that it agrees with core's `on_unit_scale` on every code). An identity map that renames the
unit (hPa to mb) applies to every statistic, keeps the samples bit for bit and rewrites the
unit.

### 2.15 Map geometry — `mercator.hpp`, `point_index.hpp`, `great_circle.hpp`, `nearest_on_ground.hpp` (Phase 4 G1)

The GUI's picking and in-view counts and Phase 6's pairing (`docs/gui-design.md` §5.3).

**Web Mercator.** `MercatorPoint` is a point on the normalized plane: `x` in [0, 1) east
from the antimeridian, `y` in [0, 1] south from the latitude limit, as in MapLibre's tile
coordinates. `MercatorPoint::make(MercatorXy)` checks finiteness and range;
`to_mercator(Location)` clamps latitude to ±`mercator_latitude_limit` (85.0511…°, where
the projected world is square) and sends the poles exactly to `y` = 0 and 1; longitude 180
is `x` = 0. `from_mercator` inverts it within the limit. `MercatorDistance` is a finite,
non-negative distance in world widths: `in_world_widths(d)`. Screen pixels become one
through `view::ViewScale::distance_of` alone (`docs/gui-design.md` §5.4), with the scale
taken from the view, so no zoom level and `2^zoom` round trip rounds it. `MercatorPoint`
and `MercatorDistance` store `-0.0` as `+0.0`, so `MercatorDistance` is strongly ordered
(`compare_finite`). `finite.hpp` holds the checks every such type makes: `is_finite`,
`without_negative_zero` and `compare_finite`, public because `view`'s `Pixels`,
`StyleZoom` and `ViewScale` make them too.
`distance_in_mercator` measures the shorter way round in `x`, so points either side of the
antimeridian are close, as on the map.

`MercatorBox::make({.west, .width, .north, .south})` is closed on every side: `x` from
`west` in [0, 1) eastward across `width` in [0, 1] world widths, `y` from `north` to
`south`. Width 1 is the whole world round (`spans_world()`), width 0 a line. When
`east() = west + width` passes 1 the box crosses the antimeridian and goes on from `x` = 0
to `east() − 1`. `MercatorBox::of_view({.center_x, .center_y, .width, .height})` is what a
map view shows: the center (unwrapped, any finite `x`) plus and minus half the extent,
reduced once into [0, 1) with `x − floor(x)` (a result that rounds to 1.0 is 0), `y`
clamped to [0, 1], and the whole world from a width of 1 up. The camera builds it from the
center and extent, not from the corners' wrapped longitudes, which cannot tell a view
across the antimeridian from one that is not, nor a view wider than the world from a narrow
one.

**`PointIndex`.** A static flat k-d tree in KDBush's layout. `build` copies the points
with their input positions, splits each range at its median with `ranges::nth_element` on
alternating axes (x first) down to leaves of at most 64 points, and keeps two arrays: the
`uint32` positions and the points, interleaved (x, y) because every visit reads both.
That is 20 bytes a point retained and nothing per node; building peaks at about 44 bytes
a point (the entries being split, then the two arrays). Building takes O(n log n) expected
time (`nth_element` is linear on average). Queries walk the tree with each subtree's
bounding rectangle (from the splits) and allocate nothing:

| Query | Returns | Cost |
|---|---|---|
| `for_each_in(box, f)` | `f(index)` for each point in the box | O(√n + k) for k points |
| `for_each_within(center, radius, f)` | `f(Neighbor)` for each point at most `radius` away | O(√n + k) |
| `nearest_in_mercator(center, radius)` | `optional<Neighbor>`: the nearest point at most `radius` away; the lowest index wins a tie | O(log n + t) on average, t the points at exactly the best distance |
| `nearest_in_mercator(center, radius, accept)` | the same over the points `accept(index)` takes; `accept` is asked only of a point that would win | O(log n + t) when most points are taken; up to `for_each_within`'s when few are |

"At most `radius`" compares squared distances, inclusively. Each subtree's lower bound is
measured the shorter way round in `x` with the same `wrapped_dx` as the points'
distances, so it is never above any of them, not even by an ulp, and an inclusive limit
never prunes a point at exactly that limit. The nearest search orders candidates by
(distance², index) and reaches as far as the best so far. Two indexes are equal if and
only if they were built from equal sequences.
`build(span<const MercatorPoint>)` and every query are `constexpr`; `build(span<const
Location>)` projects first. Past 2³² − 1 points `build` throws `std::length_error`, as a
vector does past its `max_size`.

**Great circle** (decision 71). `distance(Location, Location) -> Length` is the haversine
distance on a sphere of `earth_mean_radius`, the WGS 84 mean radius 6,371,008.8 m. The form
is ill-conditioned only near the antipodes (decimeters). `initial_bearing` returns a
`Bearing` (degrees clockwise from north in [0, 360)), or `nullopt` where no direction
exists: the same point, its antipode, or any `to` from a pole (every way from the north
pole is south). The CLI's `--near` uses `distance`, with its radius parsed as a `Length`;
of equally near stations the first in the catalog wins.

**`nearest_on_ground`** (`nearest_on_ground.hpp`, Phase 6 P2) is the nearest point by
`distance`, for pairing: `(index, center, radius, locate[, accept]) ->
optional<GroundNeighbor{index, Length}>`. `ground_box(center, radius)` bounds the circle on
the plane, 1 % and a meter wider for rounding; its columns are `asin(sin δ / cos φ)` either
way, or the whole world once the circle reaches a pole. `core::distance` decides among the
points in it. `locate(i)` gives the exact position, which the caller has: the index holds only
plane coordinates, clamped past 85° (keeping the positions too would add 16 bytes a point to
every index for this one query). Equal to a scan of all points bit for bit, at both poles,
past the limit and across the antimeridian.

**Constant evaluation.** `<cmath>` is not `constexpr` everywhere (§1.1), so the projection
and the great-circle functions are not. The index needs only a square root, for the
distances it reports: `detail::square_root` is `std::sqrt` at run time and
`detail::correctly_rounded_square_root` in a constant expression, a digit-by-digit
integer square root of the 53-bit mantissa with a guard and a sticky bit, so the two agree
bit for bit (a run-time test checks a million random bit patterns, subnormals included).
A negative or non-finite argument makes the constant expression ill-formed; `-0.0`
returns `-0.0`, as `std::sqrt` does. `detail::radians_per_degree` is the one
degrees-to-radians constant.

### 2.16 Queries and station types — `provider/query.hpp`, `provider/query_defaults.hpp`, `provider/station_type.hpp` (Phase 4 G2)

What the app's query (the Details bar) asks and how each catalog station is typed (`docs/gui-design.md`
§4.2, §4.3, §4.7, §5.2). Both are in core so the CLI can use them (D70, D77).

- **Query.** One struct per provider holds what a request needs, and `Query<P>` names it
  the way `Capabilities<P>` names the capabilities. Units and the display zone only change
  how a result is shown and stay in the view. The range is a `QueryRange`:
  `Latest{WindowSpan}` (a preset; it ends at now floored to the minute) or
  `Between{TimeRange}` (Custom). `range_at(range, now)` resolves it and is
  `RangeOutOfBounds` only when the floored end or the begin leaves ±`max_abs_time_ms`.
  `ResolvedRange` keeps a range with the instants that it was once, for a saved answer: `make`
  takes no others than the range allows (its own for `Between`, any as long as the span for
  `Latest`).
  - `coops::Query{range, product, datum}`: `ProductChoice` is a product without its
    datum (the three level kinds, `Meteorological`, `AirGap`). Neither it nor
    `LevelKind` has a default (`ObservedLevel::series` is `Required`), so a query without
    a product does not compile. The datum is `Required` too. It is kept while a met
    product is chosen, so choosing water level again brings it back.
    `product_of(choice, datum)` builds the `Product`, one product per choice at each
    datum.
  - `usgs::Query{range, series}`: a `ByParameter`, from `choose_series`. Continuous values
    only, since a day range is the site's calendar days, which core never derives from
    instants (D34).
  - `ndbc::Query{range}`: every column comes in one request, so the column shown is the
    view's choice.
  - A query is the tab's state, not a request: two `Latest` queries are equal at
    different times, and two queries can make one request. To decide whether to fetch
    again, compare what `make_request` returns.
- **`make_request(…, query, now)`**, one overload per provider. The range is checked
  first, then `offered`. Each returns its own narrow error, and
  `to_query_problem` widens any of them to `QueryProblem` (`RangeOutOfBounds`,
  `coops::NotOffered`, `usgs::NotOffered`):
  - CO-OPS `(station, caps, query, now)`: `coops::RequestProblem` =
    `variant<RangeOutOfBounds, coops::NotOffered>`. constexpr.
  - USGS `(station, SiteSeries, query, now)`: `usgs::RequestProblem` =
    `variant<RangeOutOfBounds, usgs::NotOffered>`. `usgs::SiteSeries` holds the site's
    metadata series (`UsgsProvider::series`) and is built only explicitly from a
    `SeriesSet`. The catalog's `Capabilities<Usgs>` hold only the D33 subset, so they
    do not compile there.
  - NDBC `(station, query, now)`: `RangeOutOfBounds` only. constexpr.

  Each result converts to `ProviderRequest`, the variant of the three request types.
- **Defaults** (§4.7), each an order of preference and the first entry the station offers:
  - `coops::default_datum` takes the first datum of MSL, MLLW, MHHW, MHW, MTL, MLW,
    NAVD88, IGLD85, STND that the station `serves` (`offered` uses the same predicate).
    A station with an observed series serves STND and the datums it lists; one without
    serves its table's datums, or MSL alone with no table. Either way STND or MSL is in
    the order, so the function is total.
  - `coops::default_product` tries water level first: the 6-minute pair, the hourly pair,
    observed at 6 minutes, hourly and 1 minute. Then the met products at 6 minutes (wind,
    pressure, air and water temperature, then the rest), air gap, and predictions at 6
    minutes last, so a met or air-gap station with harmonic predictions starts at its
    sensor. Every candidate is checked at the default datum. A `static_assert` checks
    that every met product is in the order once. The tests check two laws over all 24
    kinds of station (observed, met and air gap each present or not, times three kinds
    of predictions): there is a default exactly when `station_types` is not empty, and
    the default is shown under one of those types.
  - `coops::default_query(caps, range)` is that product at that datum, or `nullopt`.
  - `usgs::map_parameters` are the D33 parameter codes: 00060, 00065, 62620, 62619. The
    catalog target (io) and the CLI's offer check use them. `default_series(site)` tries
    `default_parameter_order` (62620, 62619, 00065, then 00060; a `static_assert` checks
    that it is a permutation of `map_parameters`), each with an instantaneous Primary
    series, at the sublocation `map_default` picks.
    `choose_series(site, wanted)` is the wanted parameter at that sublocation when the
    site has it, else `default_series`. `nullopt` means there is nothing to ask.
    `usgs::default_query(site, range)` is `default_series` over the range.
  - `ndbc::default_column(has)` takes WSPD, WVHT, PRES, ATMP, then WTMP, the first for
    which the predicate `has(Quantity)` holds.
- **Station types** (D70). `StationType` has one enumerator per type of every provider,
  and `TypeSet = EnumSet<StationType>`. `station_type_table` gives each type's provider
  and token. A token is network-qualified (plan decision 116): the provider's token, `.`,
  and the type's name (`name_of`): `noaa_coops.water_level`, `noaa_coops.met`,
  `noaa_coops.air_gap`, `noaa_coops.predictions`, `usgs.stream`, `ndbc.buoy`,
  `ndbc.fixed`, so two networks may both have a `water_level`. A `static_assert` checks
  that the table is indexed by enumerator, that it ends at the last enumerator (`is_last`,
  an exhaustive switch, so a new enumerator breaks the build until it has its row), that
  each token is unique and of that form, and that each provider's rows form one run.
  `source_of` is an exhaustive switch, asserted against the table. `station_types_of<P>()`
  lists P's types in table order. `parse_station_type_token(token)` reads any token;
  `parse_station_type<P>(text)` takes a token or one of P's names, and is `unknown` or
  `other_provider` (for the CLI's `--type` usage error). `station_types(caps)` assigns the types:
  - CO-OPS: water level, met and air gap by their sensors. Predictions only when the
    station has none of them and harmonic predictions (`any_interval`). A station that
    serves none of these, such as a subordinate station without sensors, has no type.
  - USGS: every site is `stream`.
  - NDBC: `buoy` when the platform type is one of `ndbc_buoy_platforms` (`buoy`, `tao`,
    `dart`, `usv`; stations with only DART data are not in the catalog, D39), exactly.
    Every other platform type is `fixed`: `fixed` (C-MAN), `oilrig`, `other`, and any
    type NDBC adds.

## 3. HWM statistics — `hwm.hpp`, `hwm_stats.hpp` (D16, D17, D25)

**Boundary and dry rule.** `model_value(raw, LengthUnit) -> expected<WetDry,
ElevationError>` applies the dry rule first (`raw <= -999`, so `-inf`, `-99999` and
`-DBL_MAX` are `Dry`); anything else must pass `checked_elevation`: finite and
`|value| <= max_elevation_m = 1e4 m` (a prefilter of `|raw| > 1e300` keeps the unit
conversion finite for any double). The HWM reader (§5.7) builds `ground` and `observed`
through `checked_elevation` and `modeled` through `model_value`; non-finite and
out-of-range are `ParseError`s, never `Missing` or 0. Elevations are therefore bounded
by 1e4 m, so no square, product or sum of marks overflows; `NonFiniteMoments` is a
backstop for marks built some other way.

**Classes.** Break and error comparison is on a 1 nm grid: `detail::grid_nm` is the
meters value times 1e9, `round_half_away`, after saturating at ±1e6 m (monotone, and it
keeps `round_half_away`'s `|v| < 2^62`). `classify` is `upper_bound` on the grid and
`ErrorClasses::make` is `adjacent_find(greater_equal)` on it, so breaks closer than about
1 nm (or both beyond 1e6 m) are rejected. The contract: a decimal tie goes to the upper
class, exactly, for inputs with at most 9 decimal places in meters or 5 in feet or inches
(what a survey or a model writes). The raw-double comparison is wrong for many decimal
ties in meters as well as feet (`2.3 − 1.8` is `0.4999999999999998` against a break of
0.5), and v4 was not "always upper": it compared raw doubles in the file's unit, so
observed −9.94 ft and modeled −6.44 ft (error `3.499999999999999`) fell *below* the
3.5 ft break; the feet path is worse because `Length` stores SI, so each side is first
multiplied by 0.3048 (28 of 77 decimal (break, observed) pairs miss the break by an ulp).
Only the comparison is quantized; no statistic is. `ClassBreaksError::not_finite` is
checked before the order; `breaks() const&&` is deleted.

**Moments.** `PairMoments` (`pair_moments.hpp`) holds the sums of pairs `(x, y)`, for marks
and for series (§3.1) alike: private state in one aggregate `Fields` (no default member
values) behind a private constructor, `n`, three means, four M2 sums. An operand without
pairs leaves the other bit-identical, so the identity is exact. `operator==` is bit-for-bit
(`bit_cast` of the fields). Welford is `operator+` with a one-pair right operand; there is
no separate function. `Moments` is `{seen, PairMoments}`: `of(Dry)` is `seen = 1` without a
pair, so `HwmStats::total` (= `seen`) `>= wet` cannot be violated. `wet_moments` is a
constexpr, header-inline `views::transform(Moments::of)` into `std::accumulate`: an
ordered left fold (as `ranges::fold_left` would be) and not `reduce` /
`transform_reduce` (they may regroup; the join is only approximately associative).
`hwm_stats` lives in `hwm_stats.cpp` (`std::sqrt`).

**Statistics.** `HwmStatsError` order: no wet marks, non-finite moments, too few for a
free fit, degenerate observed. After the fold every moment is checked for finiteness, and
so are the slope, intercept and R². The clamps are `v > hi ? hi : v` (not
`std::min` / `max`, which turn a NaN into the bound). R² is `nullopt` with no degrees of
freedom (free fit with at most 2 wet marks, origin fit with 1) and when its denominator
is zero (free: `m2y == 0`; origin: `Σy² == 0`). The free R² is `(cxy/m2x) · (cxy/m2y)`,
asserted in debug builds to be at most `1 + 4 n eps` before it is clamped to 1 (the
overshoot is accumulated rounding in the moments, a few n ulps, not one ulp;
`correlation_squared`, shared with §3.1); the origin
R² is in `[0, 1]` by construction. `fit_of` switches over `Intercept` with no default.

Derived quantities. Raw sums are reconstructed as `Σx² = m2x + n·x̄²` and
`Σxy = cxy + n·x̄·ȳ`; likewise `Σy²`.

| | free | through_origin |
|---|---|---|
| slope | `cxy/m2x` | `Σxy/Σx²` |
| intercept | `ȳ − slope·x̄` | none (`ThroughOrigin`) |
| R² | `cxy²/(m2x·m2y)` | `1 − SSres/Σy²`, with `SSres = max(0, Σy² − slope·Σxy)` (uncentered, D25; differs from v4) |
| σ | `√(m2e/(n−1))` | same |

Golden numbers come from `tests/fixtures/core/hwm/golden.py` (standard library only,
Python ≥ 3.11): exact `Fraction` sums and breaks, cross-checked against
`statistics.linear_regression` (proportional and free), `correlation` (r²) and `stdev`
(n − 1). `golden.txt` is committed; the CTest `hwm_golden_is_current` runs
`golden.py --check`, and `MOV_REQUIRE_GOLDEN_CHECKS` (on in the `ci-*` presets) makes a
missing interpreter a configure error.

### 3.1 Model against gauge — `skill.hpp` (Phase 6 P2; decisions 130 and 131)

The definitions and their reasons are in `docs/phase6-design.md` §3.2 and §3.3, the
contracts in the header. What neither says:

- **One checked pair.** `ObsVsModel::make({.observed, .modeled}, in)` is the only way to a
  pair: one quantity (by token: a gust is not a wind speed), or the predicted tide as the
  observed side of a modeled water level (plan decision 160); no direction, two units that
  convert, and for a level two stated, equal datums, neither of them STND. `comparable` asks
  that of the metadata alone, before anything is copied or converted. `matched` and `peaks`
  take the pair, so neither has a unit or a datum to refuse, and a peak cannot be worked out
  for series that nobody has checked. `ComparisonErrc` says whose unit, datum or station zero
  it is.
- **The unit comes first.** `make` converts both series to the unit the results are shown in.
  Converting a result would be wrong for a temperature: a bias of 1 °C is 1.8 °F, and
  `convert` would make it 33.8 °F. `Skill` and `PeakDifference` carry the unit.
- **One range.** `matched` and `peaks` both take the range the user asked for. `peaks` cuts it
  to the run; `matched` need not, as no observation outside the run has values on both sides,
  and it still interpolates with a model value just outside the range. `time_compared` is the
  cut range, for display.
- **One limit.** `longest_filled_step` (61 min) is both the longest step interpolated and
  the shortest gap that is none, so it is a constant and not a parameter.
- **`matched`** finds each observation's neighbors with `lower_bound`, O(n log m). An equal
  time takes the sample itself, never a `lerp`. Under two matches it looks again for steps
  that were too long at an observation: `StepTooLong` names the shortest, `TooFewTimes` is
  every other case. It is a stretch without a value there, and not the run's step.
- **`skill`** folds a `PairMoments` left to right and adds Willmott's denominator in a second
  pass, since that needs the observed mean. `Σe²` is `m2e + n ē²`, two terms that are not
  negative. `NonFiniteMoments` when a sum overflowed; a quotient that overflows drops only
  its own measure. R² is nullopt also when a sum of squares is below the smallest normal
  number: a subnormal one keeps so few bits that the quotient can be anything.
- **`peaks`** asks one question of a time, `gap_at`: which gap of this series holds or
  touches it. It is asked for the model's highest value against the observations, the
  observed peak against both series, and the model's peak near it against the model. The
  model's highest value goes first, so the gap reported is the one in the storm. Where a peak
  value occurs more than once every occurrence is asked about: a quantized gauge that stops
  on a plateau has its first highest value well before the gap. A peak at the first or last
  value of the time compared is `AtEdge`, apart from `NotObserved`: there the range ended, and
  not the gauge.
- **A peak is an interval.** `Peak` is a value with the first and last time of the neighboring
  samples that have it. A gauge read to 0.1 m holds a tide's top for an hour and more, and the
  first of these samples would make an exact model an hour late. So `delay()` goes between the
  middles, `step` is never less than the longer interval, `rounded_delay()` is no finer than
  `step`, and the 6 hours are counted from the interval's ends. Missing samples inside it are
  passed over; an equal value after a lower one is another peak, and the first counts.

Golden measures come from `tests/fixtures/core/skill/golden.py`, by the rules of the HWM
script: the committed CSV cases read as exact `Fraction`s, matched by a scan of every
neighboring pair, each root with 50 digits and one rounding, R² cross-checked with `statistics.correlation`.
CTest `skill_golden_is_current`. `matched` also equals a brute-force join over generated
times whose steps lie at, just under and just over the limit.

---

## 4. netCDF wrapper — `mov::io::nc` (`netcdf/file.hpp`)

### 4.1 Rules

| Rule | Spec |
|---|---|
| Threading (C11) | **Not thread-safe.** `file.hpp` says it once for every member of `File` and `NewFile`, `write_netcdf_atomic` and every reader built on them: the caller serializes all calls into mov::io netCDF functions, across all files. `const` means the member does not change the `File`, not that it may run concurrently. |
| Choke point | `nc_status(fn) -> int` (`src/io/netcdf/nc_call.hpp`, private) is the single entry to netCDF-C; `nc_call` passes the status to the non-template `status_to_expected`. `nc_inq_libvers`, `nc_free_string`, `nc_abort` and the destructors' `nc_close` go through it too. In debug builds an `inline std::atomic_flag` (relaxed) detects concurrent and re-entrant entry and asserts: a detector, not a lock. |
| One handle per file | `File::open` documents it (the library defect in §4.6). Debug builds list the open files **by identity** (`st_dev` / `st_ino`; Windows: volume serial number and file index, written but not compiled), taken when the file is opened, and assert on a second open of the same file whatever the spelling of the path, the working directory, a symbolic or a hard link; a file that cannot be examined (anything but "not there") asserts too. The list is touched only inside the choke point's debug entry check, so a second thread is caught as well; release builds keep no list. Every reader opens its file once and closes it before it returns (`tests/io/test_model_nc_handles.cpp`, `test_station_nc_handles.cpp` count the opens and closes). |
| Include gate | `#include <netcdf.h>` appears only under `src/io/netcdf/` (CTest `netcdf_include_gate` and `netcdf_include_gate_rejects_violations`, `cmake/CheckNetcdfInclude.cmake`). `nc_max_name = 256` is mirrored in `name.hpp` and `static_assert`ed equal to `NC_MAX_NAME` in `file.cpp`. |
| Sizes (C12) | `check_slab` runs before any allocation: the rank (`rank_mismatch`), each range against its dimension (`NC_EINVALCOORDS`, `NC_EEDGE`), `checked_product` (`overflow`), then `max_elements` and the result bytes against `max_result_bytes` (`too_large`). `read` and `read_samples` charge the whole slab; `read_blocks` charges each block, so a reader walks a slab of any size with one call. Charges: `read_samples` 16 B per `Sample` plus one block of the raw type; `read_char_rows` 2 B per char (read, then copied) plus `rows × sizeof(std::string)`, and `rows <= max_elements`; `read_strings` `n × sizeof(std::string)` up front, then each string's bytes, after each block of `string_slab_elements`. The zero-fill of `read<T>`'s result vector is not charged (not measured). |
| Cancellation | Bulk reads go in blocks of `rows_per_block(slab, limits.slab_elements)` outer indices (a block is larger only when one outer index alone is) and poll the `StopToken` before each (`Cancelled`). The data reads therefore return `io::Error`; everything else `NcError`. |
| Paths (Windows) | netCDF-C 4.9.3 reads its `char*` path in the **active code page** (`libdispatch/dpathmgr.c`, `NCpath2utf8` in `nc4_H5Fopen` / `nc4_H5Fcreate`), unless the process runs with the UTF-8 code page. `detail::nc_path` (`netcdf/path.cpp`) returns the native bytes on POSIX (tested with a Latin-1 name); on Windows it converts to the ACP with `WC_NO_BEST_FIT_CHARS`, falls back to the 8.3 short name, and otherwise reports `WrapperFault::unrepresentable_path`. The application manifest therefore sets `activeCodePage = UTF-8` and `longPathAware = true` (`docs/packaging.md`, Windows). None of this has run on Windows (§1.4). |
| Close policy | A failed `nc_close` is **never followed by `nc_abort`**: the NC4 close path frees state in its release phase without nulling it (`libhdf5/hdf5internal.c`), and `NC3_close` frees before it returns a sync error (`libsrc/nc3internal.c`), so an abort after a failed close frees twice (a debug HDF5 asserts, a release one segfaults; the test "a close that fails while netCDF-C releases the file does not crash" reproduces it). The id is given up instead: `close()` reports `NcError{close}` and netCDF-C keeps that file's entry, **one leaked id per failed close**, the accepted cost. Write handles sync first: `NewFile::finish` calls `nc_sync` (in define mode that runs enddef first); a failed sync has released nothing, and in memory it means that there is none left (§4.4); then the file's bytes are copied out, and `nc_close` with the rule above. The file is in memory (§4.4), so none of these can meet a full disk. |
| Abandoning a write | In define mode `NC4_abort` copies the path into `char[NC_MAX_NAME + 1]` with `strncpy` (no terminator for paths of 256 bytes or more) and `remove()`s that copy: for a file in memory, a file of its made-up name in the working directory. `NewFile::abandon` calls `nc_enddef` first, ignoring its status (netCDF-C clears the define-mode flag before anything that can fail), and only then `nc_abort`, which then deletes nothing. A write that ran out of memory is not aborted at all (§4.4); `TempFileGuard` removes the temporary file. The test wraps `remove` and asserts netCDF-C calls none. |
| Opening | `File::open` opens only a regular file: a directory is `LibraryStatus{EISDIR}`, anything else `LibraryStatus{EINVAL}` (a FIFO would block `open()`). The path is copied before the call. |

### 4.2 API

Public headers in `src/io/include/mov/io/netcdf/`:

| Header | Provides |
|---|---|
| `name.hpp` | `NcName` (owning, validated; a moved-from one is empty, assign to it or destroy it), `NcNameRef` (non-owning, NUL-terminated; a literal is checked `consteval`, an `NcName&&` is rejected). `NcName == std::string_view`. |
| `types.hpp` | `Type` (with **`other`** for compound, enum, opaque and vlen types; `to_type` / `to_nc_type` are one constexpr table `static_assert`ed inverse), `Numeric`, `type_of`, `readable_as` (§4.3), `sample_readable` (byte, short, int, float, double: what `read_samples` and the readers built on it read), the total `dispatch_numeric(Type, on_numeric, on_other)`, `DimInfo` (with `unlimited`), `VarInfo`, `DimRange`, `Slab`, `whole`, the public constexpr `rows_per_block`, `Global` / `nc::global`, `AttTarget` (a class, not a variant: a variant cannot forward a literal to `NcNameRef`'s `consteval` constructor), `VarOptions`. |
| `masking.hpp` | `Masking<T>` (§4.3) and `detail::exact_from<T>`. |
| `file.hpp` | `File` (read-only, from `File::open(path, limits)`; the limits are stored, so the data reads take only a `StopToken` and `limits()` returns what open got), **`NewFile`** (the write capability: neither copyable nor movable, constructed only by `write_netcdf_atomic`, handed to the body by reference; `define_dim`, `define_var<T>`, `define_char_var`, `put_att`, `put<T>`, `put_char_rows`, `end_define`; `put` and `put_att` deduce `T` from a contiguous container, `put_char_rows` takes any range convertible to `string_view`), and `write_netcdf_atomic(target, limits, body)` (§4.4). A compile-time concept test pins that `File` cannot define. |

`File` queries: `find_dim` / `find_var` (nullopt when absent, never id 0: B12),
`variables`, `chunk_shape` (nullopt for contiguous, compact and classic storage),
`reserve_chunk_cache` (grows, never shrinks, §5.4), `att_type` (one inquiry),
`text_att` (attlen-sized, B8; NC_CHAR or a one-element NC_STRING), `numeric_att<T>` (exact
type), `read<T>`, `read_blocks<T>` (one partition of a bulk read: the variable resolved
once, one reused buffer, `visit(span<const T>, DimRange outer)` per block), `masking<T>`,
`read_samples` (masks block by block straight into the `Sample` result), `read_char_rows`
(rank ≥ 1: the last dimension is the row length, every other index a row), `read_strings`
(freed through the choke point, B21). `NcError::object` names an attribute in ncdump's
notation (`var:att`, `:att`), formatted only on an error path. A moved-from `File` keeps
its path, so its `closed` errors name the file. The typed members are thin typed calls on
non-template private halves (`plan_read`, `plan_numeric_att`, `plan_put_att`, `plan_put`,
`define_numeric_var`, `plan_masking`; `for_each_block` and `status_to_expected` are not
templates either); `tests/io/test_nc_typed.cpp` runs every typed call, and its errors, for
all six types. `NcError`, `NcOp`, `WrapperFault` and `LibraryStatus` are in `error.hpp`.

### 4.3 Type rules

| `read<T>` from var type | double | float | int8 | int16 | int32 | int64 |
|---|---|---|---|---|---|---|
| double | ✓ | ✗ | ✗ | ✗ | ✗ | ✗ |
| float | ✓ | ✓ | ✗ | ✗ | ✗ | ✗ |
| byte | ✓ | ✗ | ✓ | ✓ | ✓ | ✓ |
| short | ✓ | ✗ | ✗ | ✓ | ✓ | ✓ |
| int | ✓ | ✗ | ✗ | ✗ | ✓ | ✓ |
| int64 | ✓ (time only; exact below 2^53, which `checked_time` enforces; other callers read `int64_t`) | ✗ | ✗ | ✗ | ✗ | ✓ |
| unsigned, char, string, other | ✗ | ✗ | ✗ | ✗ | ✗ | ✗ |

- `read_samples` masks in the native type and only then widens and unpacks (B4, B9).
  64-bit integers are `type_mismatch` for it.
- `put<T>` requires the variable type to equal `T` exactly.
- Masking attributes (`plan_masking`, not a template, reads each once): `missing_value`,
  `valid_range` (2 values), `valid_min`, `valid_max` (1 each) are read as int64 when the
  attribute is an integer type and as double when floating, both exact; `scale_factor`
  and `add_offset` (1 each) are converted to double, exactly or `type_mismatch`;
  `_Unsigned = "true"` is `unsupported_unsigned` (callers turn it into
  `skipped_variable`, foreign files only). **`_FillValue` is strict**: the variable's own
  type and one value (`type_mismatch`, `count_mismatch`), read with its type checked and
  never through `nc_inq_var_fill`, which copies an attribute of another type into a
  buffer sized for the variable's (`libsrc/var.c`, B4). `missing_value` and `valid_*` of
  **another numeric type are accepted when every value is exactly a T**
  (`detail::exact_from<T>`, tested at 2^53 + 1, 2^63, NaN, ±∞, 0.1 to float, 0.5 to int),
  else `type_mismatch`; an unsigned or text attribute is `type_mismatch`. `valid_range`
  wins over `valid_min` / `valid_max`; the NUG's implied valid range is not applied (as in
  xarray). Byte variables get no default fill (NUG: "if the data type is byte and
  _FillValue is not explicitly defined, then the valid range should include all possible
  values"); `NC_NOFILL` means no fill.

### 4.4 Atomic write — `write_netcdf_atomic` (C16)

The mechanism is `detail/atomic_file.hpp`, shared with the text writer
(`write_file_atomic`): stage 0 `check_target_replaceable`, 1 create, 2 body, 3 close,
4 `fsync_file`, 5 permissions, 6 rename, 7 `fsync_dir`; stages 4–7 are `commit_temp`, which polls
the stop between 5 and 6. That is the last moment at which a stop can leave the target as it was. A
`FaultInjector{.fail_at, .code, .temp_suffix}` can fail any stage (a `body` or `close` fault happens
after the real stage ran; the `fsync_dir` exemption below applies to injected codes too, which is
how it is tested). Errors always name the *target*, as the caller spelled it.

**A netCDF file is built in memory** and its bytes are written as a text's are, in 64 KiB chunks
with a stop poll before each. The reason is a full disk: HDF5 cannot let go of a file it failed to
write, `nc_abort` ends the process, and the space stays taken. Built in memory, no HDF5 handle
touches the disk, the error is the system's (`ENOSPC`), and one `FaultInjector` serves both formats.
- `NewFile` is `nc__create(NC_NETCDF4 | NC_DISKLESS)` without `NC_PERSIST`, under a made-up name;
  `finish()` syncs, copies the bytes with HDF5's `H5Fget_file_image` (`netcdf/image.cpp`, the only
  HDF5 call of our own) and closes. The file is byte for byte the one `nc_create` writes to a
  disk, which a test pins. The copy, `open_file_image`, refuses with `NC_EDISKLESS` unless exactly
  one open file has the made-up name. We can find the file in HDF5 only by its name, and if another
  netCDF file were open under the same relative name, the copy would have that file's bytes.
- `nc_create_mem` is not usable: netCDF-C 4.9.3 creates its file without the order of creation
  (`NC4_image_init`), so a reader lists the variables by name, and no program can open the
  file to edit it (`nc_open(NC_WRITE)` is `NC_ECANTWRITE`).
- While the file is built there is no disk, so `EACCES` (netCDF-C's word for any failed
  `H5Fcreate`), `NC_ENOMEM` and `NC_EHDFERR` are taken to mean that memory ran out: the error is
  `FileError{write, not_enough_memory}`. Then HDF5 has lost part of the file and `nc_abort` would
  end the process, so the id is given up, along with the memory that the file holds. A debug HDF5
  may abort when such a process exits. After any other error the file is whole and is aborted, which
  frees it.
- Ten of 71 allocations, failed one at a time, still end the process: netCDF-C and HDF5 do not
  check them, mostly in `nc__create`.
- The cost is memory: HDF5's copy, which grows by reallocation, and ours. For six series with a
  year of minutes each (a 16 MB file) the write's own peak is 61 MB, against 10 MB for a write to
  the disk. An export's process peaks at 275 MB either way from its second file on, since shaping
  needs more.

- **Temporary name** `.mov-<16 hex>.tmp` in the target's directory (fixed length, so a
  255-byte target name cannot make it too long); 64 random bits from
  `std::random_device`, no retry on collision. The text writer creates exclusively in one
  step (`fopen(temp, "wbx")`; the body writes through a small `std::streambuf` over that
  `FILE*`), so there is no reopen by name; a failed write, flush or `fclose` keeps the C
  library's `errno` (`ENOSPC` and friends), cleared before each call so a stale value
  cannot leak in. `TempFileGuard` is armed after a successful create, so a name
  collision never deletes someone else's file.
- **Target checks:** an existing regular file without owner-write permission is
  `permission_denied` (stage 0, `FileOp::open`) and nothing is created; otherwise the new
  file gets the existing file's permission bits before the rename (`FileOp::permissions`
  on failure). Nothing is set when the bits already match, and a file system without modes
  (`ENOTSUP`) has none to keep. A directory is `is_a_directory`, before anything is written.
- **Links:** a symbolic link at the target stays, and the file it names is written, whether or not
  that file exists yet. Up to 40 links are followed. The temporary file is beside the file named.
- **Not kept:** the inode (hard links to the old file keep the old content), the owner, ACLs and
  extended attributes.
- **After a crash** the temporary file stays. `remove_abandoned_writes(target)` removes those in
  the target's folder, by the exact name pattern, that are older than a day; the app calls it
  before an export, and the key file does the same after a minute.
- **Directory fsync:** `EINVAL`, `ENOTSUP` and `EOPNOTSUPP` mean the file system has no
  such operation and are **success** (no durability flag; plan §6, open items). Any other
  failure comes *after* the rename: the target is the complete new file, the temporary
  file is gone, the error says the rename may not survive a crash. The series writers (station
  netCDF, IMEDS) return `FileWritten{warnings, not_durable}` for this case, so the warnings are not
  lost; `io::file_written` makes one from the result of any write.
- **macOS:** `fcntl(F_FULLFSYNC)` first; `fsync` only if that fails with `ENOTSUP` /
  `EINVAL` / `ENOTTY`. **Windows:** `FlushFileBuffers` on the temporary file;
  `MoveFileExW(REPLACE_EXISTING | WRITE_THROUGH)` with up to 5 attempts 20 ms apart on
  `ACCESS_DENIED` / `SHARING_VIOLATION` (scanners and indexers); no directory step. Not
  verified (§1.4).
- The body returns `std::expected<void, E>` with `E` convertible to `io::Error`
  (concepts `AtomicNcBody`, `AtomicTextBody`); a `void`, `bool` or `int` body is a
  compile error. A body's error is returned unchanged and leaves the target
  byte-identical. A body may throw: the guard removes the temporary file and the
  exception propagates.

### 4.5 Bug classes 4–15

| Bug | Fix |
|---|---|
| B4 | No untyped API; typed reads; fill compared in the native type; narrowing reads refused; exact-type `put`. |
| B5 | RAII `File`; one choke point; `--wrap` open/close count tests (§7.2); every reader opens once and closes before returning. |
| B6 | `open` returns `expected`; on failure no `File` exists to close. |
| B7, B11 | `read_char_rows` stride comes from the dimension. |
| B8 | `text_att` sizes from `nc_inq_attlen`, capped by `max_att_bytes`. |
| B9 | `Masking` covers fill, default fill, `missing_value`, valid range and NaN. |
| B10 | `att_type`, then a read of any signed integer type, then `Epsg::make`; text, floating or unsigned is `type_mismatch`, never a code. |
| B11 | `parse_cf_time_units` + `CfClock` + `checked_time`. |
| B12 | `find_*` return `optional`; dimensions are found by name and variables matched to them by id, never by position; there are no name→id maps. |
| B13, B14 | `extent` → `optional`. |
| B15 | `put_att` byte length, exact `put` counts, `put_char_rows` padding. |

### 4.6 Library defects found (netCDF-C 4.9.3 with HDF5 2.1.1, the vcpkg pins)

Neither is ours; neither has been reported upstream (plan §6, open items).

1. **Segfault inside HDF5** when a file is open through one handle, the same file is
   opened through a second handle whose `NC_STRING` data is read and that handle is
   closed, and the file is then opened again and `nc_inq_var` of the string variable is
   called: the stack ends in `H5F_addr_decode` from `H5T__vlen_disk_isnull`, from
   `H5D_get_create_plist`, from `nc4_get_var_meta` (the vlen fill value is converted with
   a null file pointer). A short program using only netCDF-C reproduces it. It is not in
   the tests because it crashes; the tests never hold two handles on a file whose strings
   are read. v5 files have no `NC_STRING`, foreign files may (SN §12.5), hence the
   one-handle rule of §4.1.
2. **Renaming a variable breaks the file:** `nc_open(NC_WRITE)`, `nc_redef`,
   `nc_rename_var(obs_count -> count)`, `nc_close` all return 0, but after reopening
   `nc_inq_var` gives `NC_EHDFERR` for every variable with dimensions. The same rename
   through netCDF4-python (netCDF-C 4.9.3 with HDF5 1.14.6) works, and our library reads
   that file. Renaming the coordinate variable `time` fails at once ("Problem with HDF5
   dimscales"). v5 never renames, so it matters only to tests: the validation tests
   build what editing cannot make from scratch (`make_skeleton`, raw netCDF-C). A
   `_FillValue` must also be set in the same define session as its variable.

---

## 5. `mov::io` readers and writers

Rules for this section:
- **Every text `parse_*` takes a `ReadContext`** and enforces it itself:
  `parse_x(text, ..., ctx) -> expected<Read<T>, Error>`. The error is `io::Error`, not
  `ParseError`, because a parse can be `Cancelled` and `lift<Error>` does not convert a
  narrower variant. The one exception is `parse_adcirc_ascii_header(text) ->
  expected<AdcircAsciiHeader, ParseError>`: a two-line probe with no limits to enforce,
  no cancellation and no warnings. `read_x` is `read_text_file` plus the same driver.
- **`ParseErrc::too_large`** is "a `ReadContext` limit was exceeded": `line` is where the
  reader noticed, `context` is `"<used> <unit>, limit <n>"` (units `elements`, `bytes`).
  `FileError{size, file_too_large}` is only the file-size check in `read_text_file`.
  `max_elements` counts samples plus **16 per station** (a station costs a few hundred
  bytes, as much as sixteen samples, and a file of nothing but station lines would
  otherwise be unbounded).
- Every reader returns `Read<T>` (C8), projects to `Location` at the boundary (C5) and,
  for model netCDF, requires a `StationSelection` and an `Epsg` (no defaults).
- Every reader fails through `detail::fail(detail::format_error(...))`
  (`detail/reporting.hpp`); the failures of building core values map through
  `detail::to_format_error` (`detail/table_error.hpp`: exhaustive over `TableError`,
  `StationKeyError`, `StationTextError` and `ProjectionError`, no generic arm), so no
  reader invents a code; subjects taken from a file go through `detail::subject_of`
  (120 bytes on a UTF-8 boundary); units through `detail::parsed_unit`, the one unit rule
  (`parse_unit`, plus `unrecognized_unit` whose subject is the unit text *as found*).

### 5.0 Shared — `error.hpp`, `warning.hpp`, `read.hpp`, `read_limits.hpp`, `text_file.hpp`

- `Error = variant<FileError, ParseError, NcError, FormatError, Cancelled>`, with
  `Cancelled` the core's (`core/cancelled.hpp`), one alternative for io and the core's
  long computations. `ParseError` is a class, not an aggregate, so the 120-byte,
  UTF-8-boundary bound on `context` cannot be bypassed (`ParseError::make(code, {.line,
  .column}, text)`); `column` refers to the text as the parser was given it; `context` is
  raw input that the UI must escape. `FormatError` has `station` and `index` defaulted
  (designated initializers may omit them). `lift<V>` is constrained on
  `constructible_from<V, E>`, so a lift that cannot work is a compile error at the call.
- `Read<T>`: `transform` requires an object result, `and_then` a `Read<U>` result, plus
  `pure(x)`. `expected<Read<T>, E>` is `WriterT Warnings (Either E)`: an error discards
  the warnings so far (a reader that failed has no value to qualify). The monad laws are
  tested for `and_then` and `and_then_read`. `collect(thunks...)` is the applicative
  counterpart (runs in order, stops at the first error, yields a tuple) and
  `collect_read` the same over `Read` with the warnings in stage order; readers use them
  so no `operator*` on an `expected` is taken before every independent stage has
  succeeded.
- `ReadLimits` and `ReadContext` are in `read_limits.hpp` (namespace `mov::io`, not
  `nc::`: the text readers take them too). `ReadLimits` lists the real peak memory of
  each netCDF read beside its fields.
- `read_text_file` returns the bytes as stored (BOM, CRs and NULs kept; `LineCursor`
  strips exactly one BOM). The file is **opened first** (`O_RDONLY | O_NONBLOCK |
  O_CLOEXEC`, so a FIFO cannot hang the reader; Windows `CreateFileW` with
  `FILE_FLAG_BACKUP_SEMANTICS`), then `fstat`ed, then read from the same handle: what is
  checked is what is read. Errors compare as `ec == std::errc::x`: not found →
  `open` / `no_such_file_or_directory`; a directory → `open` / `is_a_directory`; any other
  non-regular file → `open` / `invalid_argument`; over `max_text_bytes` → `size` /
  `file_too_large` (before allocating); otherwise the real `errno`, never a zero code.
  `read_file_prefix(path, max_bytes)` is the same open and checks for a sniff, with no
  size limit; `detail::InputFile` (private) is that open file, read in pieces. B3 test: copy the fixture, chmod 0444, assert opening for write *fails*
  (SKIP as root), then read.
- Text helpers live in `src/io/include/mov/io/detail/` (not `src/io/detail/`: the tests
  and fuzz targets include them; they are not API): `text.hpp` (`core::ascii::next_word` and
  `skip_space` are the one white-space primitive behind `split_ws`, `split_ws_into`,
  `split_ws<N>`, `split_on`, `split_on_into`; `parse_double`, `parse_int<I>`,
  `strip_sign`; `simplified`, `to_lower_ascii`, `to_upper_ascii`, `cut_at_nul`,
  `reserve_capped`; `MOV_LIFETIMEBOUND` plus deleted `std::string&&` overloads for every
  function that returns views), `line_cursor.hpp` (1-based; one CR per line, also on a
  last line without `\n`; `"\n"` is one empty line, `""` none; `next_nonblank`,
  `peek_blank`, `peek_nonblank`, `remaining_bytes`), `parse_at.hpp` (`at`, `position_at`,
  `double_at`, `int_at<I>`: the `NumberError` → `ParseErrc` mapping once), `model_number.hpp`
  (§5.3), `station_names.hpp` (`replace_invalid_utf8`, `uniquify_ids`: the k-th later
  `A` is `A#k+1`, skipping ids taken, so `A, A, A#2` gives `A, A#2, A#2#2`),
  `civil_time.hpp` (Hinnant's `days_from_civil` / `civil_from_days` on `int64`:
  `year_month_day` has a 16-bit year while a `Time` reaches about ±285,000 years, and
  neither the text readers nor the writers may build one out of range; goldens: `+max` is
  `287396-10-12T08:59:00.991Z`, `-max` is `-283457-03-21T15:00:59.009Z`), `reporting.hpp`,
  `table_error.hpp`, `atomic_file.hpp`, `checked_product.hpp`,
  `adcirc_schema.hpp`, `station_groups.hpp`, `legacy_station_names.hpp`.
- `parse_double`: the grammar `[+-]? (digits [. digits?] | . digits) ([eE] [+-]? digits)?`
  is checked by hand first, and only then does a converter run, so neither
  implementation can accept hex, `nan`, `inf`, white space or a trailing character.
  `1e400` and a nonzero value that rounds to zero (`1e-400`, `2e-324`) are
  `out_of_range`; denormals are values; `-0` keeps its sign. Both implementations are
  always compiled (`parse_double_from_chars` only when `__cpp_lib_to_chars >= 201611L`,
  `parse_double_strtod` with an owned C locale object, `<xlocale.h>` on Apple) and
  `parse_double` calls the first when present. The locale test sets `de_DE.UTF-8` (also
  `de_DE.utf8`, `de_DE`, `de-DE`), asserts the precondition (`strtod("1,5") == 1.5`
  there) and checks every path; when the locale is missing it **fails** if
  `MOV_REQUIRE_LOCALES` is on (CMake option, on in the `base` preset; the dev image and
  the Linux CI jobs generate the locale) or the environment has
  `MOV_REQUIRE_LOCALES=1`, and skips otherwise.
- The read chain `tests/io/test_read_chain.cpp` pins, at compile time, that the CLI
  chain `read_imeds` → `convert(table, ColumnIndex{0}, foot)` → `format_csv`, composed
  with `and_then_read` and `lift<CliError>` over `CliError = variant<io::Error,
  core::UnitError>`, has exactly that error type, and at run time that the reader's
  warnings survive to the result and a non-length column yields the `UnitError`.

### 5.1 CF time — `cf_time.hpp` (C13)

`parse_cf_time_units(text) -> expected<Read<CfTimeUnits>, ParseError>` is lenient for
foreign files (CF §4.4; `core::parse_utc_datetime`, for ADCIRC's own text, stays strict):
the grammar is in the header. A fraction of any length is rounded half up to the
millisecond, and a nonzero digit dropped beyond it gives one `time_precision_dropped`
warning (`.000000` loses nothing and warns nothing). The zone offset is **applied**
(`00:00 -06:00` is 06:00 UTC); the offset digits are read with core's `DateTimeCursor`,
errors at the sign. Probes in the tests: `hours since 1800-1-1 00:00:0.0`,
`seconds since 1970-01-01 00:00:00.000000`. Not `constexpr` (a `ParseError` holds a
`std::string`); `unit_ms`, `parse_cf_calendar` and `gregorian_reform` are.

`CfClock::make(units, calendar)` is the reproducibility check, once per variable: the
`standard` calendar with an epoch before 1582-10-15 is `epoch_before_gregorian_reform`,
which a reader reports as `unsupported_calendar`. `clock.at(value)` is then only the
per-value range check (`checked_time`; under `standard` a result before the reform is
`nullopt` → `time_out_of_range` with the index). A clock cannot be made for a pair that
is wrong in every value, so a reader cannot forget the check. Time variables of model
files are read in their own type (an int64 time masked by `masking<int64_t>`, so a fill is
`time_missing`; others through `read_samples`) by one helper shared by the ADCIRC,
D-Flow and station readers (`src/io/model_netcdf.hpp`, private).

### 5.2 IMEDS — `imeds.hpp`

The header carries the full read and write contract. The v5 rules it applies, and why:

- Fields split on any run of ASCII white space (v4 split on single spaces, so tabs were
  not separators); rows are exactly 6 or 7 words (N3: v4's grammar read the 2 of
  `2015 07 01 00 00 2.605` as the second and `.605` as the value); blank lines are
  skipped (N13); a 3-word line of three integers right after a row is a cut row, not a
  station (a station with an integer name and integer coordinates can only start a
  block or follow a station).
- Coordinates are latitude first (the one format in the tree with that order) and go
  through `Location::make`.
- Only the exact legacy sentinels are masked (C9, the owner's veto of a `<= -999` rule
  here: `-99998.9` and `-999` are values). A v4 header may carry a unit where the datum
  goes (`NOAA UTC ft`): a lone third word that is not a datum but is a unit of a family
  is the unit. ADCIRCModules begins line 3 with a percent sign and prints its null as
  `-1.797693e+308`; both are known (`docs/model-formats.md` §4).
- Each station's rows go through `normalize`; equal names get `#2`, `#3` ids (IMEDS has
  no id column, so the id is the name made unique); a NUL in a name becomes U+FFFD
  rather than cutting the name (C14's "cut at the first NUL" is for fixed-width char
  arrays; an IMEDS name is a token and cutting could leave it empty).
- The driver polls `ctx.stop` every 4096 lines and 4096 stations.
- Lines 1 and 2 are comments, and no form of them is an error. Other programs do say the quantity
  and the unit there, and nowhere else: `% IMEDS generic format - Water Level` and
  `% year month day hour min sec watlev(m)`. What is read from the file the user cannot change
  afterwards, so only these two forms are read. The unit must be one of a family. The quantity must
  be `value`, or a name in a closed table that has `water level`, `water_level` and `watlev`, in any
  case; "Predicted Water Level" is not in it. An unknown name in either line, or a unit that
  the quantity cannot have, leaves the column generic, and the user can state what it is.
- Line 3 holds against line 2: where their units differ, line 3's is taken and the reader warns
  (`header_units_disagree`). `unknown` there is no unit, so line 2's is taken.
- The format has no field for what is measured, so predictions could pass for observations. The
  writer therefore puts the quantity's token into the source, the one word that readers leave alone.
  Our reader takes a registry quantity from there under two conditions. It must stand after our own
  name, since `NOAA_water_level` may be another program's word for something else. And it must not
  stand beside a datum that the quantity cannot have. What the source names holds against lines 1
  and 2; a file that names no quantity in any of the three has the generic `value`.

Write format (D15), byte-pinned by `tests/io/test_imeds_format.cpp`:

```text
% IMEDS generic format
% year month day hour min sec value
{source}[_{quantity}]    UTC    {datum | none}    {symbol(unit) | unknown}
{name}    {lat:.6f}    {lon:.6f}
{yyyy:04} {mm:02} {dd:02} {hh:02} {mi:02} {ss:02} {value:14.6f}
```

The quantity is its token (`MetOceanViewer_water_level_prediction`), left out for the
generic `value`. Times are floored to whole seconds; non-values are omitted (N18: v4
printed −DBL_MAX); each run of white space or `,` in a name becomes `_` (an empty name
becomes `station_{k}`); lines end in `\n`. IMEDS rows are instants, so daily values
(decision 34) have no IMEDS form: the `DailyAtStation` overloads of `format_imeds` and `write_imeds` are
deleted, so writing them does not compile. A caller that picks the format at run time (the
CLI, the UI's format menu) asks `io::accepts_daily(ExportFormat)` (`export_format.hpp`)
before it fetches and reports `FormatErrc::unsupported_cadence`. No caller visits every
format generically, so no run-time overload is kept.
Findings behind the rules:

- LF §12 counts 15,363 non-header data lines for `mllw.imeds`; the file has 15,362 rows,
  7,681 per station (the count included header line 1, which has 7 words).
- A `{:.6f}` value of −1e-7 prints `-0.000000` and reads back as −0.0, equal to 0.0 under
  `Sample`'s `==`.
- The `{:14.6f}` width is a minimum: 17-digit and 1e300 values widen the row (pinned).
- The writer's `duplicate_times_dropped` and `time_precision_dropped` counts are a
  partition: a dropped row is not also a cut row. `value_reads_as_missing` values are
  written anyway, because a reader masks exactly those texts.
- Round trip: every fixture reads, writes and reads to an equal table; the second read
  warns only for what the file still says (`duplicate_station_id_renamed`,
  `empty_station`).
- **Cost, measured** (release build, `getrusage` peak, including the generated text; a
  throw-away test): 9M station lines (151 MB) stop at the 8.4M-station limit after 2.4 s
  with peak RSS 876 MB; 2M stations all named `A` (20 MB) parse and assemble in 4.0 s with
  peak 962 MB (about 450 bytes per station once assembled, the `uniquify_ids` map and set
  included); 10M sorted rows of one station (250 MB) 2.8 s, peak 751 MB; the same
  unsorted (sort and dedupe path) 4.1 s, peak 675 MB. So a row is about 40–50 bytes at
  peak, and the default `max_elements` (2^27, "about 1 GiB of doubles") allows several GB
  for a text file.
- The "stream failed, stop the export" path of `write_imeds` / `write_csv` (a full disk)
  has no test: the flush callback returning false is not reachable without a failing
  stream.

### 5.3 ADCIRC ASCII — `adcirc_ascii.hpp`

The contract (request, record grammar, partial runs, values, hot-start overlap, errors)
is in the header; `detail::adcirc_schema(kind, grid)` (`detail/adcirc_schema.hpp`) is the
schema both ADCIRC readers share, so the same run read from either file gives equal
tables (a test compares them, and the ASCII and netCDF legacy fixtures agree to 1e-9):
61 → `water_level` (m); 62 → `current_u`, `current_v` (m s-1); 71 → `air_pressure`
(mH2O; the station netCDF writer converts to hPa); 72 → `wind_u`, `wind_v` (m s-1);
labels are the registry long names; no datum is stated and no `datum_unknown` warning
raised (that warning is a station-netCDF concept). On a projected grid the vector
components are the grid-relative generics of D28. Decisions behind the behavior:

- **The kind is the caller's**; nothing is inferred from the file name (v4 went by
  suffix). NCOLS must equal `column_count(kind)` (`wrong_column_count`).
- **NSnaps is a hint.** Records are read to the end of the text; more than NSnaps gives
  `more_snapshots_than_header`, then the hot-start overlap is normalized with
  `core::normalizing_order` over the shared axis. There is no `trailing_text`: garbage
  after the last record cannot be told from a damaged record, so it is `corrupt_record`
  if more text follows and a dropped cut-off record (`partial_record_dropped`) if it is
  the last thing. Any last line without a newline is cut off (a finished ADCIRC file
  always ends with one; a cut file's last number can be a truncated one that still
  parses); a blank unterminated tail is white space, not a cut. Fixture
  `elevation_restart_past_header.txt`: 144 planned, 100 written, restarted from record 90
  (155 records, the restart disagreeing at record 100) gives 144 times,
  `more_snapshots_than_header` 11, `times_reordered` 1, `duplicate_times_dropped` 11,
  `conflicting_duplicate_times` 1, and the first run's record 100 is kept.
- On a **selected** station the index must be `i + 1`: a line out of step is a record
  with lines lost or doubled. The lines of unselected stations are not read, except that
  a blank line is never a station; damage in them goes unseen. The time field goes
  through `parse_model_number`, so `D` exponents work.
- The N7 partner rule applies to fill (`<= -999`) only: a fill in either component makes
  both `Missing`; a `NaN` / `****` token makes only its own component `Missing` (the
  magnitude is `Missing` through `combine` either way). `nonfinite_masked` counts tokens
  of complete records only, subject `first at line <n>`.
- **Reservation (review blocker).** Nothing is reserved from the header. After the first
  complete record the reader reserves for `remaining bytes / that record's bytes + 1`
  records, capped by `min(NSnaps, estimate, max_elements / cells)` through
  `detail::reserve_capped`, so a header claiming 2^60 records costs about twice the
  text at most. `tests/io/test_adcirc_allocation.cpp` (its own executable,
  `mov_io_alloc_tests`, since it replaces the global `operator new`) counts the bytes:
  2.5 kB for a tiny text with a 2^60 header, 177 kB for 100 kB of text after the first
  record (an honest header: 1.7 kB), and under 16 kB when `max_elements` is small or a
  station file claims 10^8 stations.
- Structure: a record is a `variant<Complete, CleanEnd, CutOff, Malformed>`; the scratch
  row and the columns are shaped `[variable][selected position]` like
  `core::Variable::per_station`; the reader is built once and consumed (`read() &&`).
- `detail::parse_model_number` (`detail/model_number.hpp`): `parse_double` plus what
  Fortran writes. `NonFinite` for `NaN` / `Inf` / `Infinity` (signed, any case),
  all-asterisk fields and a number that overflows or underflows a double; the `D`
  exponent (`1.5D+02`) and a **letterless exponent only as a sign and exactly three
  digits at the end of the token** (`1.5-100`; `1-5` and `1.5-10` are not numbers). The
  rewrite is in a 64-byte buffer, only for tokens with no `E`; `parse_double` still judges
  the result.

**Station file.** `parse_adcirc_station_file(text, crs, ctx)`: one `Projector` per file,
its `approximation_warning()` appended. Projection failures are told apart: an unknown CRS
is `FormatError{unsupported_crs, "EPSG:n"}`, an unopenable database
`projection_unavailable` (tested with `MOV_PROJ_DATA` naming a garbage `proj.db`), a point
PROJ cannot transform `bad_coordinates` with the station; a position that is not a
`Location` stays `ParseError{out_of_range}` at the latitude field or the first coordinate
(`detail::position_at`). The count line is split like the others (`2,stations` is 2).
The rest follows ADCIRC's own reading of these lines (`docs/model-formats.md` §3.1): the
magnitude of the count, no line past it (`extra_station_lines`), `D` exponents, and a name
that keeps its commas and ends at an exclamation mark.
Order matters: the name is cut at the first NUL (C14) by the word join *before*
`replace_invalid_utf8`, which would turn a NUL into U+FFFD.

**Throughput** (release build, GCC 14 `-O3`, `mov_io_model_text_tests "[.throughput]"`,
one thread, warm cache, one host):

| Input | Size | Speed |
|---|---|---|
| fort.61, 3000 stations × 400 records, 3 stations selected | 37 MB | about 2500 MB/s (14 ms): an unselected line costs a `memchr` and a blank test |
| the same, all 3000 selected | 37 MB | about 170 MB/s (216 ms) |
| HWM file, 300000 marks | 11 MB | about 120 MB/s (98 ms) |

A 1 GB output with a handful of stations selected reads in under a second; with every
station it is a matter of seconds and 16 bytes per sample of memory.

### 5.4 ADCIRC netCDF — `adcirc_netcdf.hpp`

The contract is in the header. Decisions behind it:

- What ADCIRC writes, by version: `docs/model-formats.md` §2. `detail::AdcircRun`
  (`src/io/adcirc_run.hpp`) holds what the global attributes say of the run (`ics`, `nws`, `slam0`,
  `sfea0`), read once. The rules that follow from it are pure functions there.
- `AdcircNcRequest{kind, cold_start, crs, stations, axes}`: the caller names the kind (as the
  ASCII request does) and the catalog still reports the one the file has. A kind the
  file lacks is `missing_variable` (`partner_variable_missing` for a missing `v-vel` /
  `windy`). Detection is a global `model` of `ADCIRC` (cut at a NUL, trimmed); anything
  else, **including an attribute that is not text**, is `not_this_format`.
- **The file's CRS is not read** beyond `ics` (D28): `x` / `y` are in the `crs` the caller
  states; `HorizontalProjectionEPSG` and `EPSG` belong to the station dialects. `ics`
  (global, int) 1 is Cartesian and 2 or 20–24 spherical; a spherical one with a projected
  `crs`, or 1 with a geographic one, is a `crs_mismatch` warning from `inspect` and `read`.
  The legacy
  fixtures have `ics = 2` and store `x` and `y` as **floats**: the stations are the
  floats' values.
- **Exchanged axes.** Serial spherical runs of ADCIRC write latitudes to `x`.
  `detail::station_axes` decides from the values of the whole file (never from the
  selection, so `inspect` and every `read` agree): `station_axes_exchanged` when a value is
  no latitude, `station_axes_judged_exchanged` by the projection's center,
  `station_axes_uncertain` when neither tells. No doubtful case is silent, whichever way round it is
  read. This applies only for a geographic `crs`. The requests' `axes` (`AxisOrder`: `automatic`,
  `as_written`, `exchanged`) overrules it, for any `crs`, without a warning.
- **Units and wind stress.** `detail::adcirc_columns` takes the system of units from the
  data's `units` and, for the wind file, velocity or stress from `nws`; `adcirc_schema`
  turns both into columns. A wind velocity is in m s-1 whatever the label says
  (`wind_unit_ignored`).
- **Clock.** With `cold_start`: seconds after it, calendar proleptic Gregorian, and
  `time:units` is only looked at (if it parses and its epoch is **more than a second**
  from the cold start, `cold_start_differs`). Without: `units` and `calendar` through
  `parse_cf_time_units` with an `epoch_used` warning, less an exclamation mark and what
  follows it (a comment of the `fort.15`; the catalog and the warnings show the text as
  written). `time:base_date` has the same date uncut. It is taken instead when `units` is what a cut
  at 60 characters leaves of it, or when `units` has no date. Any other `units` was changed after
  the run and stands. Units that do not parse (or are absent), without such a `base_date`, are the
  NCDATE placeholder, `cold_start_required` (never a `ParseError`); a placeholder that parses
  (`1970-01-01`) is taken at its word and `epoch_used` is what tells the user.
- **Values.** Dry is judged on the *unpacked* value before the attribute masking, so the
  file's `_FillValue = -99999` gives `Dry`, not `Missing`, while the library's default
  fill (9.97e36) and `missing_value` are `Missing`. Each component is read into
  `Gathered{columns, flat fill bitmap}` and one `combine_partner_fill` pass makes both
  components `Missing` wherever either was fill (N7). `dispatch_model_numeric` (shared
  with D-Flow) instantiates double, float, int8, int16 and int32 only and fails
  `type_mismatch` for anything else (a first version let the "other" arm succeed and
  produced an all-`Missing` column; the test over `int64` and `ubyte` data catches it).
- Limits: `selected × times × columns` over `max_elements`, or its `Sample` bytes over
  `max_result_bytes`, is `NcError{too_large}` before any value is read; a catalog with
  more stations than `max_elements` is `too_large` before a list is made. The whole
  file's coordinates and names are read however few stations are selected (they are
  small next to the data). Station names: bytes before the first NUL, white space
  simplified, invalid UTF-8 replaced; the row length is the file's (tested for 10, 50 and
  300).

**Chunk-aware reads.** What the readers decide is which stations share a `read_blocks`
call and what the library keeps in memory between blocks (`detail/station_groups.hpp`):
`File::chunk_shape(name)` gives the chunk sizes; `grouping_for(chunk_shape, station_axis)`
groups selected stations in the same chunk column (index divided by the chunk size along
the stations, found by the id of the station dimension, not a position) into one read of
the span from the first to the last; without chunks, stations within `contiguous_stride`
(1024) of each other share a read. `reserve_chunk_cache`: when the chunk of a variable is
bigger than netCDF-C's default cache (16 MiB) and fits `max_result_bytes`, the cache is
made one chunk big.

Method: `tests/io/measure_adcirc_netcdf.cpp` (hidden `[.measure]` cases), release preset,
GCC 14, Xeon E5-2696 v4 (shared host), ext4; the median of seven timed reads (five for
the deflated files; three, marked `n=3`, when the warm-up took more than 5 s) after one
untimed read, in milliseconds (the hidden test prints the ranges, which are not
reproduced here). "per column" reads each
station alone (v4's strided reads), "one block" reads the whole span of the selection,
"readers'" is `grouping_for`. **Read the figures as orders of magnitude.**

1000 stations × 10000 steps of doubles (80 MB), chunked:

| chunks \ selection | 1 station | 10 neighbors | 10 spread (every 100th) | 100 neighbors | 100 spread (every 10th) | all 1000 |
|---|---:|---:|---:|---:|---:|---:|
| **1 step × 1000 stations** (netCDF-C default; what ADCIRC writes) per column | 115.2 | 1072.6 | 1003.4 | 9074.6 n=3 | 8386.2 n=3 | 85079.3 n=3 |
| … one block | 115.4 | 130.6 | 100.5 | 136.9 | 127.1 | 534.0 |
| … readers' | 115.7 | 131.5 | 100.5 | 140.2 | 126.2 | 495.9 |
| **100 steps × 100 stations** per column | 6.2 | 14.1 | 41.2 | 73.2 | 96.6 | 736.9 |
| … one block | 7.4 | 9.7 | 55.0 | 46.2 | 104.2 | 494.0 |
| … readers' | 6.7 | 10.0 | 39.7 | 35.1 | 88.1 | 496.9 |
| **1000 steps × 10 stations** per column | 4.0 | 7.8 | 11.8 | 49.2 | 79.2 | 481.1 |
| … one block | 3.8 | 7.0 | 167.2 | 51.8 | 259.8 | 618.7 |
| … readers' | 3.9 | 6.8 | 11.3 | 36.9 | 76.8 | 352.5 |
| **10000 steps × 1 station** per column | 4.1 | 6.5 | 7.7 | 43.4 | 41.6 | 384.6 |
| … one block | 3.6 | 8.2 | 718.8 | 81.2 | 928.4 | 1190.7 |
| … readers' | 3.4 | 7.6 | 6.7 | 41.5 | 37.4 | 383.0 |

- On the layout netCDF-C gives a variable with an unlimited time dimension (one chunk per
  step, all stations in it; ADCIRC writes it so) a read per station touches every chunk
  of the file each time: 1000 stations take about 85 s, a block read 0.5 s, and ten
  stations spread across the file still take ten times longer.
- On a layout chunked by station a block read over a spread selection reads every chunk
  column in between: two orders of magnitude slower for ten stations a hundred apart
  (0.7 s against 7 ms). Neither fixed strategy is right for both, so the choice follows
  the chunk columns; the readers' column is within noise of the better one, or better
  where the groups are narrower than the span, in every row.

10000 stations × 2000 steps of doubles (160 MB), not chunked:

| storage \ selection | 2 far apart (0, 9999) | 2 apart by 1000 | 2 apart by 100 | 2 neighbors | 10 neighbors | 10 spread (every 1000th) | 100 neighbors |
|---|---:|---:|---:|---:|---:|---:|---:|
| **netCDF-4 contiguous** per column | 58.2 | 58.2 | 59.1 | 58.4 | 274.2 | 270.2 | 2651.8 |
| … one block | 37.8 | 34.3 | 31.7 | 31.3 | 31.7 | 37.2 | 37.8 |
| … readers' | 58.2 | 34.3 | 32.0 | 31.3 | 31.7 | 37.2 | 37.5 |
| **classic CDF-1 record variable** per column | 24.4 | 25.7 | 25.8 | 25.2 | 79.9 | 85.9 | 696.0 |
| … one block | 91.9 | 23.9 | 19.4 | 18.3 | 18.9 | 88.4 | 25.8 |
| … readers' | 23.6 | 23.9 | 19.4 | 18.3 | 19.0 | 87.8 | 25.8 |
| **CDF-2, fixed dimensions** per column | 18.2 | 18.5 | 17.4 | 17.8 | 70.6 | 78.3 | 646.5 |
| … one block | 83.2 | 16.0 | 11.3 | 10.6 | 10.6 | 78.6 | 16.6 |
| … readers' | 17.5 | 15.9 | 11.2 | 10.7 | 10.6 | 79.7 | 16.7 |

- A classic file shows the gap `contiguous_stride` exists for: two stations 9999 apart
  read about four times faster separately (24 ms against 92 ms), two stations 1000 apart
  the same either way, and neighbors about 1.4 times faster as a block.
- Contiguous netCDF-4 shows the reverse, by less: a block read is 1.5 times faster even
  for the far-apart pair (38 ms against 58 ms), because HDF5 reads a contiguous hyperslab
  differently from the classic library. The finite stride therefore costs 1.5 times
  there and gains four times in classic files; neither is an order of magnitude, and the
  stride is one constant.

Deflated chunks longer than a block (1000 × 10000, deflate level 1, readers' grouping;
`slab_elements` is the block size, the default 2^20 being 1048 steps of 1000 stations):

| chunks | `slab_elements` | all 1000, default cache | all 1000, `reserve_chunk_cache` |
|---|---|---:|---:|
| 10000 steps × 100 stations (1.0 M elements) | 2^20 / 2^23 / 2^25 | 628 / 632 / 642 | 531 / 541 / 520 |
| 2000 steps × 1000 stations (2 M elements) | 2^20 / 2^23 / 2^25 | 616 / 832 / 879 | 558 / 771 / 839 |
| 10000 steps × 1000 stations (10 M elements, 80 MB) | 2^20 / 2^23 / 2^25 | 2390 / 1041 / 881 | 704 / 956 / 927 |

The 80 MB chunk is ten blocks long and larger than the default cache, so each block
decompressed it again: 2.4 s for all stations; with the cache one chunk big, 0.7 s (3.4
times faster) at the price of 80 MB of cache while the file is open, and larger blocks do
no better (0.9 s): **the cache is the fix, alignment of the blocks to `chunk[0]` is not
needed**. Chunks of 1 M and 2 M elements are cached by default and unchanged. One station
of a 10000 × 1000 chunk still costs the whole chunk (about 200 ms): the price of the
layout, not of the reader.

### 5.5 D-Flow FM his — `dflow.hpp` (D26: synthetic fixtures only)

The contract is in the header. Decisions behind it:

- Dimensions are found by name (`time`, `stations`, `name_len`, and `laydim` if present)
  and every variable is matched to them by id equality, never by position or a name-to-id
  map (B12). The layer count is `laydim`'s length; `laydimw` is only ever a reason to
  leave a variable out (v4 asked `laydimw` and counted `laydim`).
- A request carries only what selects data: `FlatChoice{source}` or `AtLayer`, whose only
  constructor is `AtLayer::make(const Layered&, one_based)`, so the layer is one that
  catalog entry has; `long_name` and the layer count are display data of the catalog.
  `read_dflow` also checks the layer against the file's own `laydim` (a stale catalog is
  `layer_out_of_range`); a layer for a flat variable, or none for a layered one, is
  `dimension_mismatch`.
- The derived variables come after the file's, in v4's order, when their inputs are all
  there with one shape (the 3-D speed needs layered inputs); the inputs of each are a
  span over a constexpr table indexed by the enumerator. The tokens are what v4 sessions
  stored.
- **Derived series** move the components' columns into one station's series at a time
  and move the derived samples out, so the peak is the input columns plus one station's
  series and one copy of the axis (it was both columns and the axis for every station at
  once). `VectorErrc` and `VerticalErrc` map by case (units to `noncanonical_unit`, the
  rest to `dimension_mismatch`). A column-wise derivation in core (`magnitude(span u,
  span v)` plus a derived-meta function) would also remove the axis copy; it is a change
  to `vector_series` left for the owner (plan §6, open items).
- **The file's CRS is not read**: D-Flow FM writes `station_lon` / `station_lat` for
  spherical models and a `projected_coordinate_system` variable, and neither is
  consulted, because no real his file was available to check them against. Unverified
  against a real file: that `station_x_coordinate` is present in a spherical model, the
  `time:units` strings (LF A6), and the `(time, stations)` coordinates (step 0 is used
  with `coordinates_from_first_step`).

### 5.6 Station netCDF — `station_netcdf.hpp`

The writer's contract (`validate_station_netcdf`, `write_station_netcdf`) and the readers'
(`inspect_station_netcdf`, `read_station_netcdf`, and for daily files
`read_daily_station_netcdf`) are in the header; SN §11, §12 and §12.9 are the rules, errors and
warning order of each kind, SN §16 the daily file's. Files: `station_netcdf_dispatch.cpp`
(entry points, version parsers), `station_netcdf_write.cpp`, the daily file
(`station_netcdf_daily.{hpp,cpp}`: daily values become a one-column table at each day's 00:00
that the table writer writes with the daily additions, and a daily file's table becomes days
again; the writers' input `DailyAtStation` and `ColumnSublocation` are in
`daily_at_station.hpp`, not in core, because they are the writers' input shape and no core
operation takes them), the v5 reader
(`station_netcdf_v5.hpp`: `station_netcdf_open.cpp`, `station_netcdf_samples.cpp`, whose
row-wise reader the foreign reader shares), the foreign reader
(`station_netcdf_foreign_{facts,open,schema,read}.cpp`), the legacy reader
(`station_netcdf_legacy.cpp`), what the three share (`station_netcdf_dialects.hpp`,
`station_netcdf_shared.{hpp,cpp}`), the names, attribute values, WKT and chunk rule
(`station_netcdf_format.hpp`, including the one `writable_token` predicate the writer and
every reader use for column tokens), and the one classification rule `detect_file` and
the station reader share (`netcdf_kind.{hpp,cpp}`). All private.

Writer decisions:

- Everything that can be refused is decided first (`plan_write`, also behind
  `validate_station_netcdf`), so no file is created for a refused table; the body of
  `write_netcdf_atomic` only defines and puts. The verdict depends on the schema, the
  stations and the options, never on whether a sample is Dry; the warnings are computed
  from the plan, not pushed while planning. Samples are written one station row at a
  time (a model table is never copied whole); the unit conversion is the `Affine` applied
  per value while a row is written, not `core::convert(StationTable, ...)`, which takes
  the table by value. The identity is skipped, so `-0.0` keeps its sign.
- Reserved names are checked on the schema only: a generic token may not be a name the
  format uses (built from the `NcNameRef` constants), nor `<token>_status` of **any**
  column (every column reserves its status name), nor exceed 249 bytes (`NC_MAX_NAME`
  with `_status` appended). No escaping.
- `units_metadata` on every temperature unit (CF 1.11 §3.1.2): `temperature: on_scale`
  for registry quantities, `temperature: difference` for `difference`,
  `temperature: unknown` for generic ones (the IOOS checker accepts it).
- Determinism: two writes of the same table at the same `now` are byte-identical.
  Idempotence: writing a table read back from a v5 file gives no warnings, and the file
  reads back equal (tested with a table that needed every normalization).

Reader decisions (v5):

- No variable may use an unlimited dimension (`unsupported_layout`). With that, a v5 file
  cannot have zero stations or a zero-length sample dimension (netCDF has no fixed
  dimension of length 0), so there is no separate zero check.
- Variables not over the sample dimension are ignored (what a newer minor version needs,
  SN §13); other ancillary variables than `<data>_status` are ignored too. Flags are
  read raw: a flag outside `valid_range` is `bad_flag`, not masked.
- **Padding.** In the incomplete layout each group of selected stations reads
  `min(obs, max n_s + 1)` elements of each row: its longest station's samples and the
  first padding element, which must be fill (SN §12.4); whatever else of a station's
  padding that read covers is checked too, and `check_result_size` charges exactly those
  elements. `PaddingCheck::whole` reads and checks every padding element and is charged
  selected stations × `obs`. Only the samples kept become `core::Sample`s; the padding is
  checked in the raw type. `obs_count` is read as integers without masking: a fill value
  is negative and so `bad_obs_count`.

Reader decisions (foreign CF and legacy; the owner's decision 30 settled the quality
flags, datums, time order, the water-level pair, Kelvin, the name rules and id
substitution):

- Classification order: v5 marker, ADCIRC (`model`), D-Flow (station coordinate
  variables), foreign CF, legacy. ADCIRC and D-Flow come before CF because their files
  can carry CF attributes. A file that names another `metoceanviewer_format` is
  `other_format_netcdf` / `not_this_format`, not foreign CF; a v5 file *without* the
  attribute reads as foreign CF. The foreign file's CF version is the one the rule read
  from `Conventions`; there is no invented default.
- No dialect label: v4's writer (A) and reader (B) files read the same way, so
  `LegacyOrigin` records the facts (`fileformat`, a `stationId` variable, the width of
  the station numbers). The six-digit spelling is accepted when the file has the station
  coordinates; CRMS (C) is `unsupported_netcdf` / `not_this_format`.
- Foreign variables are found by what CF says they are (`cf_role`, `standard_name`, the
  CF §4.1 / §4.2 unit spellings, `axis`, `coordinates`, `sample_dimension`,
  `instance_dimension`); a variable named by any `coordinates`, `bounds` or
  `grid_mapping` attribute is not data. **Time** is the best-ranked candidate: (1) the
  coordinate variable of its dimension, (2) listed in a `coordinates`, (3)
  `standard_name` / `axis`, (4) units alone; a tie is `unsupported_layout` naming both. The
  layout is a `ForeignSampling` variant (each alternative holds its own station dimension
  and helper variable) and where the samples are is a `Placement` variant (matrix, run
  starts, sample owners); no `-1` sentinels.
- **Bounded reads:** a `(time, station)` matrix is read as many time steps as the
  selected stations' samples reach (plus the first padding element), never the whole
  `obs`. The incomplete scan without `obs_count` reads the whole time variable and is
  charged `stations × obs` against `max_elements` (a 2^40 `obs` without `obs_count` is
  `too_large`, from `inspect` too).
- Generic tokens are made in two passes with `writable_token`: every variable that can
  keep its name or its registry token claims it first, then the others get substitutes
  (every byte outside `[A-Za-z0-9_]` becomes `_`, a leading non-letter gets `v`, at most
  64 bytes, then `_2`, `_3`, ...) with `variable_renamed`. Generic quantities v5 wrote read
  back with no warning.
- Legacy: `referenceDate` is the first 19 characters after the first NUL cut (`T`
  accepted); text after them (`Z`, `+02:00`) is `tz_assumed_utc` with that text (blanks,
  UTC and GMT say nothing); absent is 1970-01-01 with `epoch_used`. Seconds come from
  int64, int or double variables, masked in their own type. Data are float or double,
  masked in the variable's type (the default fill is masked, `-99999` is a value, B9).
  Stations must agree on `units` and `datum` (`inconsistent_metadata`).

Findings:

- **ncdump prints double attributes with 15 significant digits** (`_FillValue =
  9.96920996838687e+36`), and prints a newline in a text attribute as `\n` on the same
  line. The committed CDL (`tests/fixtures/io/station_netcdf/*.cdl`) is the real
  `ncdump -h` (netCDF-C 4.9.2, Ubuntu 24.04); the golden check runs twice, in every preset
  with the C++ header dumper (`tests/io/support/nc_header_dump.cpp`, raw netCDF-C) and in
  the compliance job with the real ncdump, with `ncdump_probe.nc` keeping the two in step.
- cfchecker 4.1.0 reports 0 errors and 0 warnings on all three canonical files (a CF-1.8
  copy) with INFO only (`crs_wkt` syntax not verified; `obs_count` has no `units`). IOOS
  compliance-checker 6.1.0 `cf:1.11`: 0 errors and exactly the one waived warning (time
  `units_metadata`) on each file, `temperature: unknown`, `difference` and `value` (no
  `standard_name`) included.

**Compliance job** (`format-compliance` in `.github/workflows/ci.yml`; locally
`tools/check_station_netcdf.sh`, which builds `station_nc_fixtures` in the dev container,
writes `build/format-compliance/`, builds the checker image `tools/compliance/` tagged
by a hash of its inputs and runs it offline with `--network none`). `tools/check_cf.py DIR
--cdl CDL_DIR [--tables DIR] [--waivers FILE]` checks every `station_timeseries_*.nc`:
IOOS `cf:1.11` (fails on an error, or on a warning no waiver in `tools/cf_waivers.txt`
matches **from its start**; each waiver names its section); `cfchecks -v 1.8 -s -a -r`
with the pinned tables on a copy with `Conventions = CF-1.8` (fails on ERROR/WARN lines,
a nonzero exit status or a missing summary); xarray `open_dataset` (the decoded ids,
names, times, values, fills and padding of the two SN §9 files compared with the C++
tables); `ncdump -h` against the golden CDL (application version masked); a waiver that
matched nothing fails the run. Pins: `tools/compliance/setup.sh` downloads the CF
standard name table v95, the area type table v13 (versioned URLs) and the standardized
region list v5 (the cfconventions.org repository at commit `83a9da12`), each checked by
SHA-256 (the name table is 4.5 MB, over the 1 MB `check-added-large-files` limit, so none is
committed); the Python set is installed with `pip --require-hashes` (CPython 3.12
x86-64); `netcdf-bin`, `libudunits2-0` and `udunits-bin` are the Ubuntu 24.04 release
versions. Negative controls, by hand: a copy with an invalid `standard_name` and a wrong
temperature unit fails both checkers and the golden CDL. The canonical files are SN §9.2
(orthogonal), §9.1 (incomplete), both with a dry sample, and a registry file with every
registry quantity, a `value` column with a datum, a grid-relative generic, a generic
temperature and a `difference`.

### 5.7 HWM file — `hwm_file.hpp`

The contract is in the header; the elevation boundary is §3's. The header rule: the first
non-blank line is a header iff it has **five to seven comma fields**, something in them, and
**no field looks numeric**, where "looks numeric" is wider than "parses" (`1e999`, `nan`,
`inf`, `Infinity`, `****` count), so a first line of `nan,nan,nan,nan,nan` is a
`bad_number` error; a words-only line with another number of fields (`# lon lat`) is a
`wrong_field_count` error, not a header. So is a row of seven whose sixth field is not modeled less
observed: only ADCIRCModules writes seven, and a row with an id in front would be read one column
off. The limit counts numbers: marks × 5. `tests/io/test_hwm_golden.cpp` reads §3's fixtures through
`parse_hwm_csv` and checks the parser against the test-only loader mark for mark and against
`golden.txt`.

### 5.8 CSV export — `csv_export.hpp` (D27, §9.1)

The format is in the header: `station_id,station_name,time_utc,quantity,value,status,unit,datum`,
CRLF, UTF-8 without a byte order mark, rows ordered station, then schema column, then
time; `time_utc` is `yyyy-mm-ddThh:mm:ss.mmmZ` with a minus sign and as many digits as
needed outside 0000–9999. Cells with `,`, **`;`** (the field separator of decimal-comma
locales), `"`, CR or LF are quoted; the `'` guard covers id, name, quantity, unit and
datum. `write_csv` streams in 64 KiB chunks; `format_csv` moves the buffer out.

Several tables go into one file through the overloads over
`std::span<const core::StationTable>`: the header once, then each table's rows in order. A
compare export uses them for its one table per export column key
(`docs/chart-design.md` §6.4); every row names its own quantity, unit and datum, so two
stations of one quantity against different datums read back apart. The single-table
functions are these over one table.

Daily values (decision 34) have overloads over `std::span<const DailyAtStation>`: the time
column is `date` (`YYYY-MM-DD`, the station's local calendar day, years as `time_utc`'s), in
place of `time_utc`, so a reader cannot take a day for a UTC instant; `statistic` (the USGS
code) and `sublocation` (empty when none, a text cell like the others) follow `datum`, since a
daily maximum and a daily mean, or two sensors of one site, would otherwise give identical
rows. Rows go by element in the given order, then day.

### 5.9 Detection and projection — `file_type.hpp`, `projection.hpp`

**Detection** is by content only, never by file name (v4 went by suffix, and a renamed
file was read as the wrong kind): the netCDF order and the text order are in the header.
Text detection tries ADCIRC ASCII first because the two-column rows of fort.62/72 look
like IMEDS station lines; IMEDS by a first line that is a `%` comment naming IMEDS, else
by structure; netCDF-4 behind an HDF5 user block (the signature at 512 · 2^k) is netCDF. A
v5 session (`.movs`) is known by its first line, in a gzip file or as text, whatever its
version; a v4 session (`.mvs`) by a dimension and a variable, as it has no attribute.
`detect_file` returns an `Error`, not a "none" kind, for a file with netCDF magic bytes
that netCDF-C cannot open (truncated, plain HDF5) and for an attribute over
`max_att_bytes`. `file_type_of` is total over both `FileDetection` and
`StationFileOrigin`, so a reader that gains an origin does not compile until its kind is
named.

**Projection** (C19). PROJ comes from vcpkg with `default-features: false` (no network,
no TIFF grids). What PROJ does without grids: it still plans a real operation where it
knows one and states its accuracy (NAD83 to WGS 84, EPSG:26915 → 4326, is a datum shift
stated as **4 m**, so it warns; WGS 84-based CRSs such as UTM zones and Web Mercator state
nothing and are exact), and falls back to a **ballpark** transformation (a null shift,
meters to kilometers off) only where it knows no operation for the point, e.g. a NAD83
point outside North America. `Projector` builds one PROJ context and transformation for
a reader with many points (not thread-safe; EPSG:4326 holds no PROJ objects);
`to_location(NativePoint)` builds one per call (a few milliseconds) with a fast path for
4326. Coordinates are x then y in and out whatever the EPSG axis order
(`proj_normalize_for_visualization`). `crs_kind` / `Projector::kind()` is `geographic`
for any PROJ geographic 2D or 3D CRS (4326, 4269, 4979, ...), `projected` for a projected
one, and `unknown_crs` otherwise (a vertical `5703` or geocentric `4978` would give
meaningless angles); `transform_failed` covers no pipeline or a non-finite result
(`1e15 m` in UTM). **Approximation warning, cost measured** (100000 points of EPSG:26915,
debug build, release PROJ): 0.07 s without asking, **21 s** asking for the operation of
every point (about 200 µs each: PROJ builds an operation object per call and there is no
cheap identity to cache on), so the operation is asked for a sample, each of the first
256 points then one in 64 (0.48 s for 100000); a file of up to 256 stations is checked
entirely. `set_projection_data_dir` stores the directory once (`std::call_once` plus an
atomic pointer; no mutex in io, C11); `MOV_PROJ_DATA` overrides it; a configured directory
means exactly `<dir>/proj.db`, and `projection_database_path()` reports it. No build-tree
path is compiled in; the tests find the vcpkg copy through a compile definition of
`test_projection.cpp` (`tests/io/CMakeLists.txt` warns at configure when `proj.db` is not
found) and provoke `database_unavailable` with a file named `proj.db` that is not a
database, because a search path *adds* nothing to what PROJ also tries. PROJ logging is
off (`PJ_LOG_NONE`). Goldens: `tests/io/utm_reference.py` computes UTM 15N (Krueger
series, GRS80) and Web Mercator without PROJ; the tests agree to 1e-7 degrees.

### 5.10 GeoJSON — `geojson.hpp` (Phase 4 G2)

`format_point_features(schema, span<const PointFeature>)` writes the map's station sources
(`docs/gui-design.md` §5.2): a `FeatureCollection` on one line without white space, feature
*i* from input *i*. Each feature is a `Point`, longitude then latitude in the shortest
text that reads back as the same double (`json_text::append_shortest`), with -0 written
as 0.

- A `PropertyName` is a lower-case ASCII identifier of at most 32 characters that holds
  its own characters. It needs no escaping and reads the same in a MapLibre
  `["get", name]` expression. Every station-type token is one, and none is `active`.
- A `PropertySchema` names a collection's properties once, in order. `make` refuses a
  name twice (`duplicate`) or more than 16 names (`too_many`).
- A `PointFeature` is a `Location` and its `PropertyValues`: one `optional<bool>` per
  schema column, 16 of them. A feature's properties are its present values in schema
  order. A value in a column past the schema's names is `ValueOutsideSchema{feature,
  column}`, and nothing is written.

The writer uses `std::format`, the JSON text helpers and `core::append_joined`, not
nlohmann. It parses nothing, so it has no fuzz target. The tests compare a golden file
(`tests/fixtures/io/geojson/`) and parse the output back with `nlohmann::ordered_json`,
checking values exactly and properties in order, for 2,000 seeded random points and the
extremes of a double.

### 5.11 Sessions — `session.hpp` (Phase 6 P3)

The format is normative in [`session-format.md`](session-format.md), its use in
[`phase6-design.md`](phase6-design.md) §6. `SessionFile` is the file's contents as plain values
of io and core: `app` maps its own types to them. Its data are nested (a layer owns its table or
its marks, an answer its series), so the places by which the text names axes and layers' data are
not in it; `core::Shared<T>` (`shared.hpp`) holds the data, is never null and compares by value, so
a snapshot copies no samples. The instants that a range was go with it as a
`core::ResolvedRange` (`provider/query.hpp`), which cannot hold others than the range allows.

- **Writing** (`session_write.cpp`): `check_session` first, then one line after the other through
  `GzipSink` (`gzip.hpp`) into `write_file_atomic`'s stream. What `check_session` lets through
  can be read back, and what is read can be written (`test_session_laws.cpp`, on sessions made up
  from fixed seeds); `session_load` is the memory that the limits count.
- **Reading** (`json/session_*.cpp`): `detail::LineSource` unpacks a line at a time with
  `GunzipPieces`, plain text or gzip, each within its limit. `LineDecoder` makes values of each line
  by itself; `SessionBuilder` (`session_read.cpp`) puts them together: which line may come next,
  whether the places are there, and what it takes in memory, counted before it is made.
  A `series` line that is spelled as the writer spells one is read without the JSON parser
  (`json/session_series.cpp`), which is where opening a session spends its time; every other line is
  the parser's, verdict and column included. `fuzz_session_series` holds the two to the same bits.
- **A newer minor version**: `json::Fault::unknown_word` marks a word the reader does not know. It
  goes up to the smallest part that can be left out whole (a layer, an answer, a station);
  everything else is an error there too.
- The catalog reader and the session reader share `json/decode.hpp` (`Decoder`, `Unknowns`,
  `identify`), their writers `json_blocks.hpp`.

---

### 5.12 v4 sessions — `legacy_session.hpp`, `legacy_path.hpp` (Phase 6 P6)

The contract is in the headers, the format in `docs/legacy-formats.md` §10. Decisions behind them:

- **A default is never passed off as the file's value.** No variable, or an empty text: the version did
  not know the setting or had nothing to say, so the optional is empty. There and unusable: empty too,
  and an entry in the row's `unusable`. Whoever needs v4's default writes the `value_or`. A calibration
  with one half unusable is none. A row without a file is a `RowFault`, and the other rows stand.
- **Damage costs the variable it is in.** An optional variable that is not v4's or cannot be read gives
  one warning and an entry in every row; the session still reads. A cancellation and `too_large` end the
  reading, and so does an error in the dimension or the file names.
- **Paths are text until the end.** Whether a path may be opened is decided on the stored text by our own
  rules, for both systems, not by `std::filesystem`, which knows only the system it runs on (and
  libstdc++'s `generic_string` drops one of two leading slashes). A path on another server than the
  session's is `NetworkFile`, a different alternative from `OpenableFile`, so an importer cannot open one
  without having written the case. Server and share are the root of the session's folder however it is
  spelt (`\\server\share`, `\\?\UNC\server\share`), so no `..` leaves them; a folder whose root is not
  known has no relative files.
- **One string per read** (`ReadLimits::string_slab_elements = 1`): netCDF-C copies a string before its
  length can be asked, and rows of a small file can all refer to one long string. Numbers are read whole.
  10,000 rows, the most that are read, take 1.3 s in a debug build.
- **Chunks of more than 10,000 elements are refused** before a read (`too_large`): a chunk is read and
  decompressed whole. A file of 249 KB with 100 rows and its time shifts in one chunk of 128 MiB took
  75 s and 152 MiB when it was read number by number; it is refused in 7 ms, at 18 MiB.
- **The time shift is rounded** to milliseconds; v4 cut, which made 4.1 h one millisecond short.

---

## 6. Layout and dependencies

```
src/core/include/mov/core/
  time.hpp units.hpp geo.hpp sample.hpp quantity.hpp datum.hpp        vocabulary I
  meta.hpp timeseries.hpp station.hpp station_table.hpp vector_series.hpp  vocabulary II
  vector_columns.hpp                                                  what follows from a table's columns
  series_ops.hpp datum_shift.hpp series_settings.hpp                   operations
  pair_moments.hpp hwm.hpp hwm_stats.hpp                               HWM
  skill.hpp                                                            model against gauge (§3.1)
  ascii.hpp utf8.hpp overloaded.hpp cancelled.hpp stop_token.hpp      helpers other layers use
  traverse.hpp enum_table.hpp joined.hpp total_size.hpp to_vector.hpp       named algorithms
  filter_map.hpp gather.hpp
  enum_set.hpp required.hpp
  version.hpp
  windows.hpp daily_series.hpp                                         provider vocabulary (§2.13)
  mercator.hpp point_index.hpp great_circle.hpp nearest_on_ground.hpp  map geometry (§2.15)
  provider/{coops,usgs,ndbc,capabilities}.hpp
  detail/core_key.hpp detail/numeric.hpp                              not API (core_detail_fence)
src/core/core_access.hpp series_rebuild.hpp                            private to the core sources
src/io/include/mov/io/
  error.hpp warning.hpp read.hpp read_limits.hpp text_file.hpp cf_time.hpp projection.hpp
  netcdf/{name,types,masking,file}.hpp netcdf_library.hpp
  imeds.hpp csv_export.hpp | adcirc_ascii.hpp hwm_file.hpp | adcirc_netcdf.hpp dflow.hpp
  station_netcdf.hpp file_type.hpp session.hpp
  detail/                 text helpers, reporting, atomic file, station groups (private; public only for the tests)
src/io/*.hpp              the netCDF readers' shared parts (model_netcdf.hpp, station_netcdf_*.hpp, netcdf_kind.hpp; private)
src/io/netcdf/            file.cpp, nc_call.hpp, ... — the ONLY place that includes <netcdf.h>
```

Dependencies point one way (`core ← io`); `cmake/Layering.cmake` enforces it and
`qt_free_sources` fails on a Qt `#include` in either.

---

## 7. Test plan

Conventions:
- Catch2 v3. Tags `[core]` / `[io]` + component; `[regression][B#|N#]` marks bug
  regressions; `[legacy]` tests `SKIP()` when `MetOceanViewer/function_tests` is absent;
  hidden tags `[.throughput]`, `[.measure]`.
- `CONSTEXPR_SOURCES` hold the `STATIC_REQUIRE` tests (built at compile time, plus a
  `_relaxed_constexpr` runtime twin), gated as §1.1 says for `variant<string>`.
- **Every value type** gets `STATIC_REQUIRE(std::regular<T> and
  std::is_nothrow_move_constructible_v<T>)`; types without a default constructor use
  `std::copyable<T> and std::equality_comparable<T>`.
- Executables: `mov_core_tests`, `mov_core_hwm_tests`, `mov_core_skill_tests`,
  `mov_core_ops_tests`, `mov_core_provider_tests` (core);
  `mov_io_tests`, `mov_io_model_text_tests`, `mov_io_alloc_tests`,
  `mov_io_text_formats_tests`, `mov_io_netcdf_tests` (with the `--wrap` shims),
  `mov_io_model_netcdf_tests`, `mov_io_station_netcdf_tests` (io), each with its
  constexpr pair. CTest gates: `qt_free_sources`, `core_detail_fence` (and
  `_rejects_violations`), `core_compile_fail_checks` (`tests/cmake/compile_fail/`,
  `compile_fail_io/`), `netcdf_include_gate` (and `_rejects_violations`),
  `hwm_golden_is_current`, `skill_golden_is_current`.
- Tooling findings worth knowing before writing a test: Catch2 treats any type with
  `begin()` / `end()` as a range, so `TimeRange` needs a `Catch::StringMaker`
  (`tests/core/test_helpers.hpp`); `bugprone-unchecked-optional-access` flags `.value()`
  even after `REQUIRE(opt.has_value())`, so tests use `value_or` or an `if`;
  `clang-analyzer-optin.core.EnumCastOutOfRange` fires on Catch2's `CHECK_FALSE` /
  `REQUIRE_FALSE` after a range-for loop, so tests write `CHECK(not (...))`;
  `CHECK_THROWS_AS` of a `[[nodiscard]]` `expected` trips `bugprone-unused-return-value`
  (cast to `void`); Clang's `-Wshadow` flags a local named `last`, `day` or `month` under
  `using namespace std::chrono`; `TEMPLATE_TEST_CASE` rejects duplicate types, and
  `int64_t` and `long` are one type on Linux and two on macOS, so lists use the
  fundamental types; GCC 14 `-O3 -Wnull-dereference` reports false positives in
  `std::string(istreambuf_iterator, istreambuf_iterator)`, on `front()` of a
  `string_view` it cannot see is non-empty, and in `vector::resize` of a
  `vector<size_t>` (`normalizing_order` builds with `reserve` and `back_inserter`).
- `tools/dev/run.sh pre-commit run --all-files` is the form that works in a worktree
  (the staged-files form needs to write git objects, and the main repository's git
  directory is mounted read-only there).

### 7.1 Core

| Component | Test cases | constexpr |
|---|---|---|
| probe | each §1 feature, SKIPping where absent; constexpr `llround` / `isfinite` / `fabs` detected, not required | ✓ |
| time | `TimeRange` make/contains; `ValidRange`; `checked_time`: NaN, ±Inf, 2^53 edge exact, 2^53+1 rejected, epoch+offset overflow, integer bound, negative values, every argument type, the double-versus-integer law on a grid; `parse_utc_datetime` forms + column of the first bad character; TZ-independent (sets `TZ=America/Chicago`, N5) | all but TZ |
| units | exact factors; in/as round trip every enumerator (1e-12 rel); `conversion` same family / incompatible / deleted cross-family; temperature affine incl. Kelvin; `parse_unit` table; `"" → nullopt`; aliases canonicalized; symbol and udunits round trips; `symbol(Unit&&)` deleted (concept check) | factors, conversion |
| geo | bounds; lon normalization; NaN; `Epsg` ≤ 0; `Epsg` not default-constructible; `NativePoint`; compile-fail cases | all |
| sample | `of(NaN) → nullopt`; `finite_or_missing`; `combine` precedence and result-type constraint; `value()` | all |
| quantity | token round trip; `info` vs the SN §6 table (data-driven, `difference` row with empty standard name and unit); `GenericQuantity::parse` rejects registry tokens and bad names; `datum_applicable` truth table; `quantity_for_standard_name` order | token, predicate |
| meta | datum on `wind_speed` rejected; `assume_*` when set → `already_set`; `with_label` total | — |
| timeseries | `make` length/order errors with index; `with_samples`; `into_parts`; `normalize`: clean fast path untouched, descents counted, first duplicate kept, conflicting count, stable order; `normalizing_order` identity, order, call arguments, agreement with `normalize` | — |
| station, station_table | `StationText` / `StationKey` / `StationId` grammars per provider; seven `DataSource` tokens; each `TableError`; check order; `single_axis` (one axis, equal axes, 1 ms difference, pooled); `series(i, k)` round trip; `from_series` schema mismatch and `TimeOutOfRange`; `StationSelection` duplicates / out of range / `applies_to`; `is_valid_utf8` table 3-7 | key, text, utf8 |
| vector_series | non-pair rejected; `assume_components`; B1 magnitude 0.0507918… (u = 0.049298094833, v = 0.012227184139); N7; direction cases incl. (−1, −0.0) → 180; zero → Missing; derived meta table (§2.9); `magnitude3` 2, 3, 6 → 7 | — |
| vector_columns | eight ways by hand; [0, 360) beside north; calm; Missing and Dry; order and meta; grid pairs; two units; stress, no unit, half a pair, two of a component → nothing; a quantity of the table's own → not derived; stations on their own axes; agreement with `VectorSeries`; real `fort.62` and `fort.72` (io) | — |
| series_ops | slice (both overloads); `shift_time` overflow at the front and the back, off-by-one; `scale_offset`; `convert` (table and series, identity, equal `OtherUnit`); `extent` (B13, B14) + `join` associativity, commutativity, idempotence and identity over 13 extents; `Bucket` identity exact, associativity exact on dyadic data (all fields, `first` / `last` included) and within 1e-9 absolute on arbitrary doubles in [−1000, 1000], ties keep the left operand, peak equals `max_element` on 200 random series, `mean()` bit-identical to the plain sum over n, the ±1.7e308 groupings equal, finite and zero; `residual` every `ResidualErrc`, join, combine rule; `tests/core/series_ops_helpers.hpp` (seeded generators, dyadic rows, optional accessors) | `Bucket` small cases, the ±1.7e308 groupings |
| datum | strings and aliases (N8); `from_heights` normalizes, MSL missing, equal duplicate ok, conflicting → error, NaN → error; `offset(d, d) = 0` even when unknown; antisymmetry; transitivity on dyadic values (exact) and random values (1e-12); F12 rows (`tests/core/datum_fixture.hpp`) | all but F12 |
| datum_shift | pinned check order; nulls / Dry kept; result datum; input unchanged on error; The Battery +0.77527 m; `rebase`: equal to `shift` by a table's offset, the unit of the series, its own datum, each `RebaseError` | — |
| series_settings | each `SettingsFault`, with its column; statement, shift and time in this order; what `core::rebase`, `scale_offset` and `shift_time` make of the same; a direction stays in its circle; raised by 0 is no shift | — |
| hwm | `is_dry` edges; `checked_elevation` / `model_value` bounds; `classify` at every break, decimal ties in meters and feet (`hwm_ties.csv`, `hwm_ties_ft.csv`: `1.8,2.3`, `11.00,12.50`, `-9.94,-6.44`, `12.49999` / `12.50001`); defaults; invalid breaks (NaN first) | all |
| hwm_stats | `Moments` identity exact, `of(Dry)` = identity, fold halves ≈ whole; `wet_moments` bit-identical to the explicit left fold and different from the reversed one; golden free and origin (F8, `golden.py`); `fit` alternative matches mode (N1); σ n−1 (D17); threshold rows (N2); legacy closed forms agree (free); every `HwmStatsError`; R² nullopt rules; 1e-12 relative | `Moments` small |
| pair_moments | the identity exact on both sides (`-0.0` too), associativity and commutativity exact on dyadic data and within 1e-12 on random pairs, any split folds to the whole; data far from zero; R² from three pairs that vary by more than a subnormal sum of squares | all but the random data |
| skill | golden measures (missing and dry samples, feet against meters at a step of 3600.1 s, °F against °C, n of 2 and 3, constant series, a step of 61 min and one 1 ms longer); every `ComparisonErrc`; both series in the unit asked for, a bias in °F of two series in °C; `matched` against a brute-force join; `StepTooLong` against `TooFewTimes`; overflow; the peaks: a gauge that fails before landfall and returns, or never does, that fails on either side of the peak, a range that ends while the water rises, a dry run, a gap at the far end of a plateau, gauges that round against exact runs, plateaus, equal spring tides, an outage far away, pressure | the value types, `PeakDifference` |
| nearest_on_ground | equal to a scan of all points in eight regions (both poles, the Mercator limit, the antimeridian), with a predicate, at the exact distance of a point; ties; a negative, NaN and infinite radius | — |
| provider vocabulary (§2.13) | `split` exact multiples, remainders, a span past the range, the whole time line, 2^64 − 1 windows counted and indexed, the view's range concepts and `std::ranges::to`, the laws on a grid and on 2,000 seeded random ranges; `WindowSpan` make and of; `aligned` floor and ceiling for negative times, refusal only at the ends of the time line (5,000 random ranges); the S8 minute law, also for a CO-OPS month (L1); `DayRange` `make` and its year bounds; `EnumSet` order, repeats, the monoid laws, `DenseEnum` refusing gaps and shuffles; `Required` and the non-default products; CO-OPS datum table round trip and pinned wire tokens, `max_window` and `shape` for every product; USGS code grammars, the statistic constants, `collection_of`, `registry_quantity` rows and `quantity_of` (equal to `parse`), `max_window`; `Sublocation` grammar; `SeriesSet` order, duplicate ids, grouping and epoch order; `resolve` by parameter (epochs, sub-ranges, precedence, sublocation choice) and by id with each `ResolveError`; `map_default`; `offered` truth tables for both providers with their check order (`serves`: STND with an observed series, MSL without; subordinate stations); NDBC `precedence`; `DailySeries::make` errors and their order; `GaugeStation` has no `datums` | all but the USGS requests, `SeriesSet`, `resolve`, USGS `offered`, `quantity_of`, `DailySeries` |

Mutations tried by hand and caught (series_ops): tie rule `<` to `<=`, `slice` end
inclusive, datum offset sign flipped, `units_differ` check removed, `first` taking the
right operand's, the `shift_time` overflow limit off by one.

### 7.2 io

| Component | Test cases |
|---|---|
| detail | `parse_double` token table (`+1.5`, `.5`, `5.`, `1e3`, `-9.9999E+004`, `0x1p3` reject, `1,5` reject, ` 1` reject, `1.5x`, `nan`, `inf`, `""`, 400-digit mantissa, `1e400` reject, `1e-400` reject, denormals) on both implementations; the locale test with the asserted precondition (`MOV_REQUIRE_LOCALES`); `parse_model_number` NaN/Inf/`****`/`D`/letterless exponents; `LineCursor` BOM/CRLF/no final newline; `split_*`; `cut_at_nul` with junk after the NUL; `uniquify_ids`; `reserve_capped`; `civil_time` goldens; concept checks for the deleted rvalue overloads |
| text_file | B3 ordering (0444 copy, opening for write fails, then read); missing file; directory; FIFO; `max_text_bytes`; `read_file_prefix`; atomic: a fault at every stage leaves the target byte-identical and no temp file; permission copy (skipped on `_WIN32`, where Wine reports 0777); read-only target refused; symlink replaced; `fsync_dir` exemption; body throws |
| cf_time | grammar cases incl. abbreviations, one-digit fields, long fractions and rounding, zones applied; calendars; `CfClock::make` pre-1582; `at` out of range; the two probes |
| nc::File | open nonexistent (B6), non-netCDF, a directory, a FIFO; moved-from → `closed`; **`--wrap` of `nc_open`, `nc_create`, `nc_close`, `nc_abort`, `nc_sync`, `remove` [linux]**: every open has exactly one close across 1000 open-then-fail paths (B5), a Catch2 listener `_Exit`s when a test case ends with `opened != closed`, `fail_next_closes` (the close really happens, `NC_EHDFERR` is reported), `fail_next_syncs`, `remove_calls` (netCDF-C's own deletions under a 240-byte directory), the B1 double-free reproduced with `sabotage_hdf5_dataset` (an HDF5 dataset closed behind netCDF-C's back; the one accepted leak settled by hand); typed reads per §4.3 incl. `put` exact type (B4) for all six types; masking: double/float fill, default fill (B9), NaN, `missing_value` vector and of another exact type, valid range, `NC_NOFILL`, `_Unsigned`, unpack after mask, the wrong-type and two-value `_FillValue` (hand-made CDF-1 files); `text_att` 120 B (B8), above `max_att_bytes`, NC_STRING of one and of several; `read_char_rows` 20/50/64/300 (B7, B11) and rank 1; `find_*` absent (B12); `define_dim(0)`; `put_att` UTF-8 bytes (B15); count mismatch; `checked_product` overflow; `max_elements` and `max_result_bytes` → `too_large`, per block for `read_blocks`; stop token honored between blocks; `NcName` empty/257 B/embedded NUL; `NcNameRef` and `AttTarget` literals (`tests/cmake/compile_fail_io/`); `read_strings` LSan (B21); `chunk_shape`, `reserve_chunk_cache`, `DimInfo::unlimited`; non-ASCII path (POSIX; `WARN` on Windows); debug choke-point re-entry and one-handle death tests via `fork()` (the child's stderr piped and matched against glibc's `assert` text; same path, other spelling, symlink, hard link, moved handle, two working directories) |
| imeds | goldens (`mllw_small`, `msl_small`); header tokens, lone unit, unknown datum, CST; quantity and unit of lines 1 and 2, in doubt none, and line 3 against them; N3; CRLF; tabs; BOM; blank lines (N13); empty; short header; bad date / number / coordinates; exact sentinels → Missing + count, −99998.9 and −999 kept (C9); `nan` / `inf` / `****`; unsorted → warning; duplicate names → `#2` + warning; invalid UTF-8 and NUL in names; truncated rows; shape per station; empty station; longitude 360; read-only (B3); format golden bytes (D15); non-values omitted (N18); sanitize; floor seconds; `wrong_column_count`; year 10000; `too_large`; every writer warning; round trip |
| adcirc_ascii | header probe; station file (names, CRLF, count mismatch, UTM 15N, bad latitude, BOM and blank lines; no name stays empty, C14); fort.61 −99999 → Dry; fort.62 B1; partner −99999 → Missing (N7); fort.71/72; −950 kept as value (vs v4 −900); NaN/`****` → Missing + count; partial record and partial header dropped + warning; cut mid-line; fewer and more snapshots than the header; mid-file corruption → `corrupt_record`; time beyond 2^53 → `time_out_of_range`; hot-start overlap and restart past the header → warnings; selection required / mismatch; `too_large`; allocation bounds (`mov_io_alloc_tests`); legacy fixtures byte-exact (`tests/fixtures/io/adcirc/legacy/`); throughput (hidden) |
| adcirc_netcdf | `make_adcirc_nc`: float, double, packed int8/16/32, int64 and ubyte data (`type_mismatch`), `_FillValue` / `missing_value` / `scale_factor` / `add_offset`, `station_name` with junk after the NUL and any row length, `time` not dimension 0, transposed data, int64 time with a fill (`time_missing`), any `time:units` and `calendar`, a missing, other or non-text `model`, `ics`, explicit chunking, deflate, CDF-1/CDF-2/netCDF-4; zeta fill → Dry, u-vel fill → Missing (N7); cold start explicit vs `epoch_used` vs `cold_start_required`, `cold_start_differs`; selection required / out of range; non-increasing → error; block read equals column read for every grouping; D28 (geographic non-4326, projected velocity / wind / scalar, `crs_mismatch`); `[legacy]` originals: catalog (`Station One...`, float coordinates, the `seconds since Met` placeholder, `ics = 2`), first and last values to 17 digits (fort.61's first station dry throughout), ASCII == netCDF to 1e-9; open/close counts (B5) |
| dflow | `make_dflow_nc`: `laydim` and `laydimw` of different lengths, flat / layered / interface variables, float, double, integer or 64-bit, per-variable attributes, blank or NUL name padding at any `name_len`, `stations` before `time`, coordinates over `(time, stations)`, each dimension and variable left out (B2, B11, B12); `AtLayer::make` 0 and n+1 (N16); `Flat` vs `AtLayer` typing and `dimension_mismatch`; derived values and meta, flat and projected; `_FillValue`; NaN; catalog excludes `laydimw`; open/close counts |
| station_netcdf | writer: SN §14.1 rows; `choose_layout`; status iff Dry; canonical conversion (ft → m, mH2O → hPa, ft3/s → m3 s-1), `noncanonical_unit`; every writer error and warning; reserved names; options; `too_many_samples` through `detail::StationNcWriteLimits`; injected `now` determinism; idempotence; a fault at every atomic stage; golden CDL; the canonical files (`mov_station_nc_canonical`). v5 reader: every §12.9 error and the warning order; the padding boundary read (a 50-station file with one 10000-sample station bounded by `max_elements = 1000`: boundary passes, `whole` is `too_large`; and `whole` sees padding the boundary read does not). Foreign: the five layouts in every variant the tests need, transposed matrices, `NC_STRING` and integer ids, packing, quality flags, datums, water-level hints, time ranking and the decoy time variable, the order of the warnings. Legacy: name_len 7/50/300 and 150-byte names (B7), junk after the NUL, `referenceDate` 19/20/120 bytes (B8) and text after it, default and explicit fill, NaN, `-99999` as a value (B9), EPSG missing / text / unknown / unsigned (B10), MHW (N8), white space (A8), duplicate ids, `inconsistent_metadata`. The hostile set (§7.3). `[legacy]` files are built at test time: no real foreign or v4 file exists in the tree. Daily files: SN §14.1's daily row (`test_station_netcdf_daily.cpp`) and the three canonical daily files. |
| hwm_file | header only if all fields non-numeric (+ warning); `1,2,abc,…` first line → `ParseError`, not a header; blank lines (N20); BOM and CRLF; 4 to 8 columns; range; Dry; header-only → `empty_input`; the §3 fixtures through the parser against `golden.txt` |
| csv_export | golden; quoting incl. `;`; `=SUM(A1)` station name → `'=SUM(A1)`; `-1.5` value **not** prefixed; Missing/Dry status; ms timestamps and years outside 0000–9999; multi-column table; daily (`test_daily_text_formats.cpp`): the `date` golden with `statistic` and `sublocation`, no element, years outside 0000–9999, streaming over several chunks; IMEDS refuses daily values (`unsupported_cadence`, no file) |
| file_type | each fixture, by content only (a renamed file is still found); v5 / foreign / legacy / other-format; CRMS-like; HDF5 user block; truncated netCDF → `Error`; `to_token` |
| projection | 4326 passthrough; 26915 point (1e-7°) against `utm_reference.py`; Web Mercator; unknown, vertical and geocentric codes; `database_unavailable`; the approximation warning (NAD83 4 m, WGS 84 exact, a ballpark point); `MOV_PROJ_DATA`; a `std::thread` per `Projector` |
| session | the words of 1.0, pinned; round trips by value and by text of a session with every member and of one with none; the 1.0 files of `tests/fixtures/io/session/`; line 1's limit and that of every other; versions, `requires`, an unknown member in every object and an unknown line in every place; what is left out of a newer file, and what refers to it; cut at every byte, packed or not; each line missing, twice, exchanged; about 60 single damages with their codes; gzip and axis bombs; every refusal of the writer; a save stopped at every poll; hidden: a year of 200 stations (`bench_session.cpp`) |
| gzip in pieces | `test_gzip_pieces.cpp`, `test_line_source.cpp`: the same as `gunzip` at every size of piece, its errors with their bytes; lines within and past their limits |
| read chain | `test_read_chain.cpp` compile-time type check plus the runtime runs (§5.0) |

### 7.3 Fixtures

- Copied byte-exact from `MetOceanViewer/function_tests`: `tests/fixtures/io/adcirc/legacy/`
  (`fort.61`, `fort.62`, `fort.71`, `fort.72`, `stations.csv`, all under 20 kB) and the
  excerpts `tests/fixtures/io/imeds/{mllw_small,msl_small}.imeds` (8 rows per station).
  The 4.2 MB ADCIRC netCDF files are read in place under `[legacy]` and skipped when the
  legacy tree is absent.
- Generated at test time with raw netCDF-C, each test into its own `ScratchDir`
  (`tests/support/include/mov/test/scratch_dir.hpp`): the wrapper's fixtures
  (`tests/io/support/nc_fixtures.cpp`, library `mov_nc_fixtures`, with the `--wrap`
  shims `nc_wrap.cpp` and the counts `nc_counts.cpp`), ADCIRC and D-Flow
  (`model_fixtures.cpp`: `make_adcirc_nc`, `make_dflow_nc`, D26), the legacy station
  files (`legacy_fixtures.cpp`: `Hmdf::writeNetcdf`'s layout, junk after the NUL, the
  20-byte `referenceDate`, CRMS), the foreign CF files (`foreign_fixtures.cpp`: CF H.2.1
  to H.2.5 and 9.2) through the builder `nc_build.hpp`, raw edits through `nc_edit.hpp`,
  and the canonical v5 files (`station_nc_canonical.cpp`). No `ncgen` exists in the dev
  image, so no foreign or legacy CDL is committed; the golden CDL of the v5 files is the
  real `ncdump -h`.
- Hand-written text under `tests/fixtures/{core,io}/`: `core/hwm/*.csv` (F8, with
  `golden.py` / `golden.txt`), `core/datum/offsets.csv` (F12), `io/imeds/*`, `io/adcirc/*`
  (built by a throw-away generator, not committed; the files are the source), `io/hwm/*`,
  and the fuzz seed corpora (§7.5).
- **Hostile-structure set** (`tests/io/test_station_netcdf_hostile.cpp`,
  `test_nc_hostile.cpp`), each file giving a specific error and no crash or oversized
  allocation:

| File | Expected |
|---|---|
| 2^31 stations (v5, foreign, legacy `numStations`) on chunked variables | `NcError too_large` (the dimension), also from `inspect` |
| time 2^40 (v5 / foreign orthogonal) | `read`: `too_large`; `inspect`: ok |
| obs 2^40, few samples per station (v5, foreign with `obs_count`, both orientations) | ok (boundary read); `PaddingCheck::whole`: `too_large` |
| obs 2^40, foreign without `obs_count` | `too_large` from `read` and `inspect` |
| `stationLength_0001` 2^40 | `read`: `too_large`; `inspect`: ok (2^40 samples) |
| a global or variable attribute of 1 MiB + 1 | `NcError too_large`; an attribute never read costs nothing |
| `time:units` of 10 kB | `ParseError bad_time_units`, context at most 120 bytes |
| NC_STRING `Conventions`: one / two | read / `missing_attribute :Conventions` |
| `_FillValue` of another type, with two values, or text, on a foreign data variable | the variable is skipped (`bad:_FillValue`); in a v5 file, or on `time` / `lat`: `NcError type_mismatch` / `count_mismatch` |
| `valid_range` of one value, `add_offset` of two, text `scale_factor`, an unrepresentable `missing_value`, a float `valid_range` on a short | foreign data variable skipped (`no_data_variables` if none is left); v5 `NcError` |
| NC_STRING id with a NULL element; id dimension of length 0 | foreign: the index, `station_id_substituted`; v5 `unsupported_layout` for the dimension |
| time all fill | `time_missing`, index 0 |
| time dimension not dimension 0 | reads |
| `HorizontalProjectionEPSG` as NC_CHAR | `NcError type_mismatch` |
| `obs_count` −1 or past `obs` | `bad_obs_count` (the station) |
| 1-D id variable | v5 `dimension_mismatch`; foreign `missing_variable latitude` |
| 3-D `time` | `unsupported_layout` (`time`) |
| `(time, station)` data in a v5 file | `dimension_mismatch` (the variable) |
| 5000 data variables | reads; over the limit `too_large` |
| `coordinates` / `ancillary_variables` / `bounds` / `grid_mapping` naming nothing | ignored (`crs_assumed` for the mapping) |
| ragged index out of range; row sizes not adding up; negative; a `rowSize` of doubles | `bad_ragged_index`; `bad_row_size`; `bad_row_size`; `NcError type_mismatch` |
| `instance_dimension` naming no dimension; both helpers for one dimension | `missing_dimension`; `unsupported_layout` |
| `referenceDate` of 1 MiB / 1 MiB + 1 | `ParseError bad_date` / `too_large` |
| a text file, an empty file, a directory, a truncated netCDF-4 | `NcError` (`open`) |
| a decoy time variable, a time-major 2^40 matrix, a scalar `platform_name`, a packed `valid_range`, `foo` with `foo_status` | `test_station_netcdf_foreign_review.cpp` |

### 7.4 Regression map

| Bug | Where | Bug | Where |
|---|---|---|---|
| B1 | vector_series, adcirc_ascii (netCDF: parity test) | N1 | hwm_stats fit alternative |
| B2 | dflow | N2 | hwm `is_dry`, threshold rows |
| B3 | text_file (ordered precondition), imeds | N3 | imeds |
| B4 | nc types; adcirc_nc, dflow, station_nc float | N5 | time `parse_utc_datetime` TZ |
| B5 | nc `--wrap` counts; every reader's handle tests | N6 | adcirc station file |
| B6 | nc open; atomic stages; station_nc handles | N7 | sample combine; adcirc partner |
| B7 | nc char rows; station_nc name_len 7/50/300 | N8 | datum strings |
| B8 | nc `text_att`; `referenceDate` 120 B | N13 | imeds |
| B9 | nc masking; legacy default fill, `-99999` a value | N16 | dflow `AtLayer` |
| B10 | geo `Epsg`; station_nc EPSG types | N17 | `empty()` |
| B11 | dflow, cf_time | N18 | imeds writer |
| B12 | nc `find_*`, dflow | N19 | spans + hardening; `StationTable` |
| B13, B14 | series_ops `extent` | N20 | hwm_file |
| B15 | nc `put_*`; station_nc | B19 | atomic writes; nothing writes `.mvs`, and legacy_session reads what a failed save left |
| B16, B26, N15, N21, N22 | retired with CRMS (D7) | B20, B21, B22 | legacy_session, legacy_path (B21: the handle test and ASan) |
| | | B17, B18, B23–B25 | later phases |

### 7.5 Fuzzing (D21)

Targets are built with Clang `-fsanitize=fuzzer,address,undefined` (the `fuzz` preset).
Clang's `-fsanitize=undefined` includes `float-cast-overflow`, so the fuzz preset covers
the double → integer casts that the GCC UBSan builds leave out (D21); `checked_time`
makes those casts unreachable anyway. CI and the `fuzz` workflow run each target for
`MOV_FUZZ_SECONDS` (default 10) seeded from `tests/fixtures/{core,io}/<target>/`; there
is no nightly run.

| Target | Reference law |
|---|---|
| `fuzz_parse_unit` | symbol and udunits round trip; identity conversion; an `OtherUnit` symbol has no leading, trailing or doubled white space |
| `fuzz_parse_utc_datetime` | the error column is inside the text; the canonical form re-parses |
| `fuzz_parse_vertical_datum` | token round trip; unknown text is reported trimmed; case and padding do not change the answer |
| `fuzz_parse_quantity_token` | registry token xor generic |
| `fuzz_parse_version` | round trip / no UB |
| `fuzz_checked_time` | result within ±2^53 ms for every value type; a separate epoch field; the double-versus-integer law; under UBSan also the double-to-int casts (16-byte header: a double, an int64) |
| `fuzz_split` (four int64: begin, end, span, grain) | `split`'s view has `ceil(length / span)` windows, the first and last on the range's bounds, consecutive and `span` long but the last (every window up to 4096, else 64 at each end and 64 spread indices); `aligned` contains the range, sits on the grain, widens each side by less than a grain and refuses only when a bound has no multiple of the grain on the time line; `WindowSpan::make` exactly for spans of at least 1 ms; no overflow under UBSan |
| `fuzz_normalize` (3 bytes per row) | the output passes `make` and equals "first sample per time"; all three counts exact; `clean()` iff nothing changed, and then output == input; re-normalizing is clean and identical |
| `fuzz_parse_double` | both implementations agree bit for bit; the verdict equals a `std::regex` of the grammar (tokens up to 128 bytes); an integer token of up to 15 digits has exactly the integer's value; the shortest `to_chars` text of the result parses back to the same bits |
| `fuzz_line_cursor` | `LineCursor` against a model (`split_on('\n')`, BOM skipped, empty last field dropped, one CR chomped); `split_ws` complete, maximal and equal to `split_ws_into`; `split_on` rejoins; `truncate_utf8` never cuts inside a sequence |
| `fuzz_parse_cf_time_units` | errors lie inside the text; accepted units round-trip through the canonical text without a warning; the same instant as local time + `+05:30` with an abbreviated unit parses equal; `CfClock::at` stays within ±2^53 ms for a double and an integer that agree on an integral value |
| `fuzz_parse_imeds` | a parse error names an existing line (or the one after the last), never the internal `corrupt_record`; non-value samples are bounded by the masked counts; an accepted file formats and re-parses to the same stations (ids from `uniquify_ids(imeds_name)`, values to 6 decimals), with value rows conserved (`values(T2) + value_reads_as_missing == values(T)`) and only the warnings the text still earns; when nothing is masked and every value is under 1e9, `format(parse(format(T))) == format(T)` byte for byte. Mutation `{:14.6f}` → `{:14.3f}` is caught in 30 s |
| `fuzz_parse_adcirc_ascii` (3-byte prefix: kind, station count, selection mask) | column lengths == axis length; times strictly increasing; a subset parse is a view of the full parse, or holds the same records plus at most one more when the whole dropped a cut-off record (a damaged line of an unselected station ends the whole's last record, not the subset's); only a reordered axis is skipped |
| `fuzz_parse_adcirc_station_file` | `size() == count`; valid locations |
| `fuzz_parse_hwm_csv` (1-byte unit prefix) | valid locations; finite `Wet` within bounds |
| `fuzz_legacy_path` | a result on a server other than the session's is never `OpenableFile`, whatever the text and however the folder is spelt; no `..` left under a root; the file name is one plain name |
| `fuzz_legacy_session` | the bytes choose, per variable of v4's writer, presence, type, shape, how much is written, texts and numbers: a file of v4's structure reads, and has no `skipped_variable`; every value keeps the header's promises; no allocation above 256 MB |
| **`fuzz_station_netcdf_structure`** | the first byte picks a template (free schema, v5 orthogonal or incomplete (one time in three a daily file, SN §16; one daily template in two with `sublocation` rows, hostile one time in five: a
leading blank, 129 bytes, invalid UTF-8, an embedded NUL), foreign orthogonal / incomplete / contiguous / indexed / single, legacy, ADCIRC, D-Flow); the rest spoil it (a missing variable, another type, a vocabulary attribute, a huge dimension on a chunked variable, a classic file, a decoy time-units variable, a data variable labeled `time`). The schema is written with netCDF-C, then `detect_file`, `inspect_station_netcdf`, `read_station_netcdf` and `read_daily_station_netcdf` (boundary and whole padding), and the ADCIRC and D-Flow inspect and read run with small `ReadLimits` (16384 elements, 4 KiB attributes, 4 MiB results). Law: no crash, UB or hang; no allocation over 256 MB (`__asan_default_options` sets `max_allocation_size_mb`); the tables are consistent (columns as long as times, times increasing, inspect equals read in origin, stations and schema, the file holds at least what a read returns; a daily read succeeds only where `read_station_netcdf` says `unsupported_cadence` with subject `local_calendar_day`, and agrees with the catalog; not
every such file reads, since the daily read also checks the samples); `detect_file` agrees with the origin the reader reports and never names a station kind the reader refuses; **a template no byte spoiled is a valid file** that must read back as the ids, times and values written, and that netCDF-C must take whole (a template it refuses in part fails as the fuzzer's own bug). `MOV_FUZZ_TRACE=1` prints whether an input is exact; `MOV_FUZZ_SCRATCH` moves the file to a faster directory (on NFS an execution took about 60 ms instead of 15). Runs (about 16 executions per second): 180 s clean (2981 runs); 300 s found the legacy template's per-station units and datum, now counted as spoiled; 300 s clean (4984 runs, peak RSS 264 MB); 600 s clean (9119 runs, peak RSS 279 MB); a later run found the legacy template in a classic file, whose int64 times netCDF-C refused, so the file had no `time_station_0001` and `detect_file` rightly called it `unsupported_netcdf`: the template now writes int seconds there (seed `legacy_classic_clean`); then 300 s clean (4912 runs, peak RSS 267 MB) and 600 s more on that corpus clean (10053 runs, peak RSS 335 MB). P5b (daily templates, 2026-10-16): a 300 s run clean (4375 runs, peak RSS 263 MB); with the sublocation rows a run found netCDF-C 4.9.2 leaking the 8 bytes of a refused `_FillValue` of another type than its variable (`nc4_put_att`, the fuzzer's own writer): the writer now refuses those itself (seed `v5_fill_value_other_type`); then 331 s clean (4521 runs, 13 per second, peak RSS 221 MB), and 331 s clean again after the review round on v5 137db451 (4607 runs, 13 per second, 659 new units, peak RSS 285 MB). |

---

## 8. Work packages

How Phase 2 was cut (the dependency graph of §6 follows it):

| WP | Scope | Depends on |
|---|---|---|
| WP1 | Vocabulary I: `time`, `units`, `geo`, `sample`, `quantity`, `datum`, the probe | — |
| WP2 | Vocabulary II: `meta`, `timeseries` + `normalize`, `station`, `station_table`, `vector_series` | WP1 |
| WP3 | `series_ops`, `datum_shift` | WP2 |
| WP4 | `hwm`, `hwm_stats`, `golden.py` + F8 | WP1 |
| WP5 | io `error` / `warning` / `read`, `text_file`, `detail` helpers, `cf_time`, `projection`, text fuzz targets | WP1 |
| WP6 | the netCDF wrapper, `write_netcdf_atomic`, `--wrap` tests, fixtures | WP5 |
| WP7 | IMEDS, CSV, the read-chain test | WP2, WP3, WP5 |
| WP8 | ADCIRC ASCII + station file, HWM file | WP2, WP4, WP5 |
| WP9 | ADCIRC netCDF, D-Flow, the block-read measurement | WP2, WP6 |
| WP10a | SN writer and v5 reader, the `format-compliance` job | WP3, WP6 |
| WP10b | foreign CF + legacy readers, `detect_file`, the hostile set, the structure fuzzer | WP10a |

---

## 9. Open items

### 9.1 Resolved: Dry samples in CSV export

Resolved by the maintainer on 2026-10-07: the CSV gets a `status` column (`value`,
`missing`, `dry`) after `value`. `value` is empty unless `status == value`, so the value
column stays numeric for pandas and spreadsheets. This extends D27's column list by one.

### 9.2 Resolved: `docs/station-netcdf.md` alignment

SN now says what the code does: the dry rule exempts D-Flow (§8.2); `vertical_datum`
applies to `water_level*` and generic quantities (§4.3, §10.2); PROJ lives in io (§10.1);
the readers return `expected<Read<...>, io::Error>` with the `FormatErrc` names of §12.9;
the writer's errors are those of `validate_station_netcdf` (§12.8); the `<q>_status`
trigger is "iff any sample of the column is Dry" (§8.2); `VerticalDatum` includes
`IGLD85` (§10.2); the legacy width rule is in §11.

### 9.3 Deferred

- The affine `Temperature` value type (no single-temperature consumer in Phase 3 either,
  `docs/providers-design.md` §3.6).
- A `DatumTable` that carries its station (plan OI 12; Phase 6, where model-vs-observed
  may need it; Phase 3 shifts no provider series client-side).
- Rotating grid-relative vector components by the meridian convergence (D28).
- A column-wise vector derivation in core (§5.5).
- The `.mvs` importer (Phase 6). Its reader is built: §5.12.
- Fuzzing netCDF from memory bytes (v5.x; the structure fuzzer covers schemas).

Resolved by the Phase 3 design (`docs/providers-design.md`; the core parts built in WP
P1, §2.13):
- `TimeRange::split` and chunk merging: `core::split` and `aligned` (§3.1), and io's
  `Part` with its left-biased `combine` (`mov/io/part.hpp`, §5.4).
- The USGS daily cadence: not a `SeriesMeta` field but its own type, `core::DailySeries`
  (decision 34, §3.4).
- `GaugeStation<P>::datums` is removed: the CO-OPS datum table moves to
  `Capabilities<Coops>` as an `optional` (§3.3).

Owner-facing questions Phase 2 left open are collected in `docs/rearchitecture-plan.md`
§6, "Open items from Phase 2".

---

## Appendix A. Design review resolution (2026-10-07)

Findings of the design review (ben-deane, sean-parent, neckbeard-nate) as triaged by the
coordinator. **R** = resolved as asked; **P** = partially adopted (reason given); **X** =
rejected.

| ID | Finding | Status | Where |
|---|---|---|---|
| Ben Q1 | error composition | R: narrow in core, one variant per layer; `lift<V>`; `Read` writer monad + chain compile test | C8, §2.12, §5.0 |
| Ben Q2 | Dry on any quantity | R (accepted) | C1 |
| Ben B1, S1, S2; Sean S3 | datum/meta consistency | R: `datum_applicable` at construction; `assume_*`; derived-meta table; datum equality known-and-equal | C3, §2.6, §2.9, §2.10 |
| Ben S3; Sean S2 | finite by construction | R: `Sample::of → optional`; `finite_or_missing` | C1, §2.4 |
| Ben S4; Sean S4 | `normalize` total over rows | R: `vector<Point>`, `adjacent_find` fast path, `descents`, conflicting warning; builder dropped | §2.7 |
| Ben S5 | narrow errors | R: one error type per function | §2.12 |
| Ben S6 | project at read boundary | R: `FileStation.location` (+ optional native) | C5 |
| Ben S7; Sean S8 | total QuickStats; NoWetMarks keeps total | R | §2.10, §3 |
| Ben S8; Sean N5 | `LinearFit` variant | R | §3 |
| Ben S9 | generic quantity identity | R: `GenericQuantity` | §2.5 |
| Ben S10; Sean S5 | folds | R: ordered left fold for `Moments` / `Bucket`; `transform_reduce` only for `Extent`; tolerance law tests | §2.10, §3, §7.1 |
| Ben N1; Sean S6 | units | R: `OtherUnit` only via `parse_unit`; `""` → nullopt; warning; deleted rvalue views | §2.2 |
| Ben N6; Sean S7 | DatumTable | R: no MSL slot; conflicts/NaN errors; total `offset(d,d)`; pinned shift order | §2.11 |
| Ben N15 | defer Temperature | P: value type deferred; `TemperatureUnit` kept, because `degC`/`degF` must classify as temperature for SN `units_metadata` and for the residual rule | C6 |
| Ben N16 | drop writer codes types rule out | R | §5.6 |
| Sean B1; Nate S6 | thread safety | R: no mutex; caller-serialized; choke point + debug assert; include gate; blocks + `StopToken`; 8-thread test dropped | C11, §4.1 |
| Sean B2 | WP graph | R: vocabulary split WP1/WP2; `DatumTable` → WP1 | §8 |
| Sean S1 | station record | R: `StationTable` (schema + axis pool + columns); `choose_layout` = `single_axis`; `ModelOutput` removed | C4, §2.8 |
| Sean N7 | transitivity tolerance | R: dyadic exact + random 1e-12 | §7.1 |
| Nate B1, B2 | time arithmetic | R: `checked_time` (both overloads), integer `CfTimeUnit`, masked time → error, fuzz targets, UBSan note | C13, §2.1, §5.1, §7.5 |
| Nate B3 | sizes | R: `checked_product`, `ReadLimits`, `too_large`, `reserve_capped`, required selection, text size check | C12, §4 |
| Nate B4 | names | R: `NcName` / `NcNameRef` (`consteval` literals) | §4.2 |
| Nate S1 | legacy names | R: `cut_at_nul` + junk fixture | C14, §7.3 |
| Nate S2 | masking | R: native-type `Masking<T>`, vector `missing_value`, `_Unsigned` → skip with warning (honoring it was rejected: no known source uses it), 64-bit rejected, exact `put` | §4.2–4.3 |
| Nate S3 | Windows paths | R: `nc_path` helper flagged for verification | §4.1 |
| Nate S4 | atomic write | R: the stages, `NC_NOCLOBBER`, abandon, `NewFile`, fault injection | §4.4 |
| Nate S5 | close policy, `--wrap` tests | R | §4.1, §7.2 |
| Nate S7 | chunk-aware reads | R + measured | §5.4 |
| Nate S10 | `Read<>` everywhere; `epoch_used` | R | §5 |
| Nate S11 | hostile set + structure fuzzer | R | §7.3, §7.5 |
| Nate S12 | non-vacuous tests | R: asserted locale precondition, B3 ordering, public N5 parser | §7.2 |
| Nate S13, S14 | text boundary | R: token table, BOM, all-non-numeric header rule, IMEDS id uniquify, `Location::make` with designated init | §5 |
| Owner | R² uncentered (D25), CSV long (D27), synthetic DFlow (D26), C9 veto (IMEDS exact sentinels; D16 model-only), formula injection, ADCIRC partial runs, Fortran NaN | R | C9, C10, C18, §5.3, §5.8 |
| — | `StationId` keeps `<=>` | X: ids are used as ordered map keys and sorted lists | §2.8 |
