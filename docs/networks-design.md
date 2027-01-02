# New gauge networks: design

Status: **design** (2027-01-02), revised after its architecture review and after the owner decided that nobody
writes to an agency. Adds gauges of the US (IOOS), Canada, the UK, Germany, Norway, Australia, New Zealand and
Japan before 5.0. The checklist of files a network touches is `adding-a-network.md`; the earlier survey is
`research/gauge-networks.md`. Where this page and the survey differ, this page is newer.

Facts marked **(probed)** were seen in live answers on 1 and 2 January 2027; **(doc)** is from the agency's own
documentation; **(search)** was read only as an excerpt in a search result; **(unverified)** was not
confirmed. Each package rechecks its facts before it is coded (CLAUDE.md).

## 0. Summary

| Network (token) | Gives | Stations | History | Datum shown by default | State |
|---|---|---|---|---|---|
| Kartverket (`kartverket`) | tide level, predictions | 33 | since about 1990, varies | NN2000 | ready |
| PEGELONLINE (`pegelonline`) | river and coast level, discharge | 740 level, 94 discharge | 31 days | NHN | ready |
| UK Environment Agency (`uk_ea`) | river and tide level, flow | about 3,600 | about 4 weeks | Ordnance Datum | ready |
| Canada (`eccc`) | river and lake level, discharge | 2,627, of which 1,764 sent data in one hour | 30 days | own zero; CGVD28 at 219 | ready |
| Japan tides (`jma_tides`) | tide level (hourly, smoothed), predictions | 70 | since April 1997 | TP at 55, else own zero | ready |
| IOOS (`ioos`) | water level | 669, of which 89 are not copies (§3.1) | years, varies | as published | ready |
| GeoNet (`geonet`) | tide level (New Zealand) | 22 | since 2022-10-30 at the latest | gauge's own zero | ready |
| Queensland (`qld_rivers`, `qld_tides`) | river level and discharge; tide level and predictions | 174; about 50 | decades; 7 days | own zero; LAT | ready |
| South Australia (`sa_water`) | river level and discharge, tide level | 245 river, 18 tide | decades, varies | own zero | ready |
| Victoria (`vic_rivers`) | river level and discharge | not counted; the site says about 900 (§3.6) | decades | own zero | ready |
| Japan rivers (`mlit_rivers`) | river level and discharge | not counted | not confirmed | not confirmed | **advised against** (§3.8) |
| Western Australia (`wa_tides`) | tide level | about 25 | to about 3 months ago | LAT | after 5.0 |

Only sources whose own published terms allow this use are built. Nobody writes to an agency (owner). New
Zealand has **no river gauges** in 5.0 (§3.5). The Bureau of Meteorology (§3.6) and Canada's tides (§3.7) are
out.

Three things decide the shape of the work:

1. The app's datum table cannot hold a station that has a gauge zero and a national datum but no mean
   sea level. Most of the new stations are like that. This changes first (§2.1).
2. Every network now has its own hand-written menu, session entry and CLI entry. Eleven more of those is
   too much. The new networks share one path (§2.3), and each then needs only
   files of its own (§4).
3. Australia has no national service that we may use. Three states have one (§3.6).

## 1. What assumes US data today

| Place | Assumption | Breaks for |
|---|---|---|
| `core/datum.hpp`, `DatumTable` | every table contains MSL (`MissingMsl`) | UK, Germany, Australia, New Zealand |
| `core/datum.hpp`, `VerticalDatum` | US datums and tidal levels only | all but IOOS |
| `fetch/spec/wire.hpp`, `WireRequest` | every request is a GET | South Australia's station list |
| `fetch/policy.hpp`, `classify` | only NDBC's 404 means "absent"; only CO-OPS' 400 is read | ERDDAP 404 is "no rows"; Tilde 404 is "unknown station" |
| `io/wire/ndbc_xml.cpp` | one flat file of self-closing elements | Kartverket |
| `view::StationChoice`, `QueryState` | the datum menu and `picked_datum` are `coops::Datum` | every network with datums |
| `io/session.hpp` | `SessionView::picked_datum` is `coops::Datum` | same |
| `view::includes_predictions`, D160 | predictions are CO-OPS' | Kartverket, Queensland tides |
| `view/export.cpp`, `catalog_stem` | an id can be used in a file name | UK ids with spaces and slashes |
| `SettingsDialog.qml`, About | names three US agencies; no place for licence text | all |

The Data panel groups networks by country (D113); it becomes a region level (§2.6).
`country_table` has every country here but Japan (`JP`), which N0 adds. Already right:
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
| `tp` | `TP` | Tokyo Peil, mean sea level of Tokyo Bay, Japan's height datum | yes |
| `cgvd28` | `CGVD28` | Canadian Geodetic Vertical Datum of 1928 | yes |
| `cgvd2013` | `CGVD2013` | Canadian Geodetic Vertical Datum of 2013 | yes |
| `cd` | `CD` | chart datum, as the agency defines it | **no**: each agency's is different |

`nn` is separate from `nhn`: 103 German level series give NN, and the two differ by centimetres that
vary with place. We do not convert between them. **N1 is nearly done and
stays as it is: N3a adds `ahd` (South Australia), `tp` (Japan), `cgvd28` and `cgvd2013` (Canada)** in one commit,
with their labels and the schemas' enums. New Zealand's datum has no source and is not added.

`DatumTable` becomes "the heights this station knows, above one of them". MSL is the pivot when known;
otherwise the first known datum in enumerator order. `offset(from, to)` keeps its contract.
`height_above_msl` returns `nullopt` for a table without MSL. `MissingMsl` goes away for
`from_heights`; the two callers that need MSL (harmonics, CO-OPS metadata) ask for it themselves.
`core/datum_shift.hpp` needs no change. A table is
for one zero: a station whose series have two zeros has two tables (§2.3).

A stage above a gauge zero stays `stnd`. With an offset in the table the app can show it on the
national datum; without one it can not, and D135 applies as today (drawn, no statistics against a run).

**What the user sees.** The datum field lists the gauge's own zero and every datum its table reaches,
in words: "Ordnance Datum (Newlyn)", "Gauge zero". The default is the national datum when reachable,
because that is what a model run can be compared with (D157); otherwise gauge zero. We never estimate an
offset ourselves.

### 2.2 Wire and fetch

- **Origins as a table.** `Origin` stays an enum; `base`, `host_of`, `policy` and the 404/400 meaning
  move to one row per origin, so a network adds one row. Every origin is https; the sources that needed
  http are gone, so there is no `http_only`.
- **A form body.** `WireRequest::method` is a `Get` or a `Post` with a form (names and values, encoded at the
  Qt edge). Such a POST reads, and is retried like a GET. It follows a redirect only with status 307 or 308:
  after a 301, 302 or 303 Qt asks again without the form, and would bring the answer to another question.
- **404 meanings.** A row says what a 404 is: `fail`, `absent` or `read_body` (ERDDAP says in the body
  whether there were no rows or no such dataset).
- **XML.** Generalize `ndbc_xml.cpp` into a small pull scanner in `src/io/wire/xml_scan.*`: nested
  elements, attributes, text, the five named entities and numeric ones, comments, the declaration. It
  refuses DOCTYPE, custom entities, depth over 16 and input over the body cap. No XML library: the
  third-party gate allows nlohmann and zlib only, and a library would bring DTDs we would have to switch
  off. NDBC moves onto it, its tests unchanged. Own fuzz target.
- **CSV.** ERDDAP's `csv0` is rows of time, number, flag. Use the line splitter NDBC's tables use, or a
  20-line one; no general CSV reader.
- **Caching.** Honour `Retry-After` as now. N2 gives an origin an `update_interval` (15 minutes at the UK, 10 at
  Kartverket): the same request inside it is answered from the cache, a Refresh too. The cache's key is the
  query as the user asked it, before "now" is filled in, so no plan rounds its range.
- **A Refresh that fetches nothing says so.** Otherwise the button looks broken. The result carries the time
  from which the service may have newer data (answer's time plus interval), and the app shows "No newer data
  before 14:35". The time in the result is N3a's (`providers`), the words are N3b's (`app`).
- **A pause begun by the body.** Hydstra says "too many requests" as error 221 inside an HTTP 200. The parser in
  io returns `ServiceError::rate_limited(origin, text, retry_after)`, with the wait if it knows one (60 s for
  221), and `fetch::refused` makes the `RateLimited` of a 429 of it: the host is held, for every fetch, and the
  exchange is tried again or ends, by the same bound. The origin's row says `limits_in_body`: there an exchange
  keeps its place at the gate until its body is read, so that no other request goes out before the pause. For
  other origins the place is free when the body has arrived. Tested with a made-up body; N10 uses it.

Starting limits, per host. Only Kartverket and Canada publish a number:

| Host | In flight | Spacing | Why |
|---|---|---|---|
| Canada, GeoMet | 2 | 500 ms | from 86,400 requests a day (one a second) they want to be told (doc) |
| JMA | 1 | 500 ms | none published; a year is 12 small files |
| ERDDAP IOOS | 1 | 500 ms | shared research server |
| UK EA | 2 | 250 ms | answers take 1 to 13 s (probed) |
| PEGELONLINE | 2 | 200 ms | none published |
| Kartverket | 2 | 200 ms | "about 20 requests per second" (doc) |
| Tilde | 2 | 200 ms | none published |
| Queensland CKAN, Hydstra | 1 | 500 ms | answers of 2 to 10 s (probed) |
| South Australia | 1 | 1 s | a year of 5-minute values took 9 s (probed) |
| Victoria | 1 | 5 s, and 60 s after error 221 | its answer names a limit: 150 (MB per hour) (probed) |

### 2.3 One path for plain gauges

A "plain gauge" network offers, per station, a short list of series, each on a datum of its own. That
describes all eleven networks here. CO-OPS, USGS and NDBC keep their own code.

#### Rules

1. **Three homes for the facts of a network.** The CLI and the netCDF writer cannot see `view`
   (`cmake/Layering.cmake`), and a glyph is no business of `core`. CO-OPS, USGS and NDBC get the same
   rows, so every table is built one way, from the provider list.

   | Home | Holds |
   |---|---|
   | `core/provider/<token>.hpp` | token, id rule, station types, credit, licence, links, caution |
   | `view/network/<token>.hpp` | label, country, rank, history limit, labels of its types |
   | `Tokens.qml`, `MapPalette.qml` | colour and glyph, by token |

2. **The heights belong to a series.** The UK's `Stage` and `Downstream Stage`, and GeoNet's sensors 40
   and 41, each have a zero of their own, and `stnd` is one slot of a `DatumTable`. So each
   `OfferedSeries` has its own `Zero`: the native datum, and the heights it has had, each with the time it
   holds from. A gauge's height changes when it is moved or levelled again: in Japan nearly all changed in June
   2026, and with one height only, 29 years of record could not be shown on TP.
3. **`cd` is resolved by the network's parser.** Only it knows which words of its agency mean chart
   datum. `cd` is converted only through the table of the same series. It is not comparable across
   stations, so `view::RunDatum::of` gives none for it and a run on `cd` is never matched to a gauge. If
   an agency says its chart datum is LAT (Queensland), the parser gives `lat`.
4. **A request carries no display datum.** The app compares requests to decide whether to fetch again
   (`query.hpp`). The answer comes on the native datum. The shift happens on the pool, where the series
   are derived for the chart (`app/displayed.cpp`, `core::gauge::on_datum`). Statistics and exports take
   the shifted series; the CLI calls the same function. When a row's two series, observed and predicted,
   have different zeros (Japan), its datum menu lists only datums that both reach, and not `stnd`.
5. **Where the heights come from.** From the answer if it brings a `Zero`, which is newer; else from the
   catalog entry. In the UK the height is only on the station page, so its plan is
   `fetch::TwoStages`: the page first, its heights bound into the request of the readings.
6. **A request names a set of keys.** An observed series and its prediction go in one request
   (D160), and Queensland's one body is not fetched twice. What the user sees as one row of the menu is
   one set of keys.
7. **Chunks are the network's plan.** The rules differ: whole 10 minute steps, at most 365 days of them
   (Kartverket), calendar years (IOOS, Victoria, South Australia), whole days plus `latest` (GeoNet). A type of
   the network's io part holds the rule (`wire::kartverket::DataWindow`), so that a chunk is a checked window
   and `wire()` cannot fail; a plan does not check times in the answer. A window may reach beyond the range.
   Shared code joins the parts, keeps the series that were asked for, and cuts them to the range. Nothing else.
8. **Every visit names its cases.** A visit over `StationChoice`, `ProviderRequest` or `RawSeries` has
   one branch constrained by `core::PlainGauge`, and no `auto` branch. A network that fits none does
   not compile.

#### The declarations

A scratch copy of this listing passed GCC 14 against the headers of 9455508b, together with a one-stage
network (Kartverket's shape) and a two-stage one (the UK's). `Heights` and `Zero` were changed for Japan later
and passed on their own. Left out here: `[[nodiscard]]`, `constexpr`, the
deleted `&&` overloads, includes, and private constructors.

**Built in N3a, the headers are the reference.** They differ from the listing in this:

- `NetworkFacts` has a header of its own (`network_facts.hpp`), and the ranges of a query too (`query_range.hpp`).
- `on_datum` returns `ShiftError`, as `core::shift` does: a height may also fail to convert. `gaps_before` is
  the time from which the height is known, set only when values before it became gaps.
- A series of an `OfferedSet` has a zero exactly when it is a height: `make` refuses a zero of another series
  (`zero_of_no_height`) and a height without one (`height_without_zero`). Where the agency does not give the
  zero's height it is `Zero::unknown(native)`. `keys_of` gives the keys of a menu's row, and `zero_of` the zero
  that holds.
- `Request` has a private constructor: `core::make_request`, or `Request::make` with what the station offers,
  is the only way to one. A plan still gives the error `fetch::UnknownSeries` for a key that it does not know (an
  old catalog may offer it) and never takes another series in its place.
- `surface_of(key, zero, shown)` alone makes a `Surface`, the identity of "A surface is a series' zero" below. On a
  national datum every series has the same surface. On `STND` it is the zero, and the series' key too when
  the zero's height is not known. No call has a default for it: each says which one, or that there is none.
- A `Wire` also has `series(request)`: the keys that were asked for. `join` leaves out every other series of a
  body, so that the parser can read all it finds.
- `join` unites what the parts say of a series' zero (`Zero::joined`): the heights of all, by `since`. Two
  heights of one time that differ by more than rounding are `inconsistent_metadata`, as are two `mean_over`.
  It answers `NoData` when no row lies in the range.
- The catalog's stage is written as the data's is: a `CatalogWire` (`chunks`, `next`, `wire`, `parse`, `entries`,
  `max_stations`) makes a `CatalogSpec`. A list of more than `max_stations` is the error `too_many_stations`, before
  a request for each station goes out. Its request is `CatalogRequest<P>{header, current}` for a build and a
  refresh alike, so `Network<P>` has no `build` and `refresh`.
- A parser that reads the answer for one station takes the station and refuses another's answer
  (`inconsistent_metadata`): a wrong code is an error, and never "no data". A known level whose height cannot be
  read is an error too; one that the service does not list is absent.
- `fetch::Fetched::newer_from` is the time of the next data.
- `core::AppNetworks`, `core::app_station_types`, `core::AppRequest` and `providers::AppProviders` are the three networks that view and
  app know. N3b deletes them.

```cpp
// core/provider/network.hpp
namespace mov::core {

/// What is true of a network wherever it is shown or written.
struct NetworkFacts {
  std::string_view credit;       // the text the agency asks for
  std::string_view licence;      // "CC BY 4.0"
  std::string_view licence_url;
  std::string_view home_url;
  std::optional<std::string_view> caution;  // "Unverified raw data"
};

/// A network served by the shared path. CO-OPS, USGS and NDBC are not.
template <class P>
concept PlainGauge = Provider<P> and requires {
  { P::facts } -> std::convertible_to<NetworkFacts>;
  { P::built } -> std::convertible_to<bool>;  // false: not in Networks (§4)
  requires P::plain_gauge;
};

// core/provider/kartverket.hpp, all of it. Coops, Usgs and Ndbc get facts and
// built too.
namespace provider {
struct Kartverket {
  static constexpr DataSource source = DataSource::kartverket;
  static constexpr bool plain_gauge = true;
  static constexpr bool built = true;
  static constexpr NetworkFacts facts{
      .credit = "Norwegian Mapping Authority, Hydrographic Service (Kartverket)",
      .licence = "CC BY 4.0",
      .licence_url = "https://creativecommons.org/licenses/by/4.0/",
      .home_url = "https://www.kartverket.no/en",
      .caution = std::nullopt};
  static std::string canonical(std::string_view id);  // upper case
  static bool valid_id(std::string_view id) noexcept;  // three capitals
};
}  // namespace provider

}  // namespace mov::core

// core/provider/gauge.hpp
namespace mov::core::gauge {

/// The network's own name of a series ("W", "level-stage-i-15_min-mASD").
/// Not empty, UTF-8, no comma or control character, at most 128 bytes.
class SeriesKey {
 public:
  static std::expected<SeriesKey, StationIdError> make(std::string text);
  std::string_view view() const& noexcept;
  friend auto operator<=>(const SeriesKey&, const SeriesKey&) = default;

 private:
  std::string text_;
};

/// One or more keys, sorted, each once. So two requests for the same series
/// are equal, in whatever order they were asked.
class SeriesKeys {
 public:
  static std::optional<SeriesKeys> make(std::vector<SeriesKey> keys);
  std::span<const SeriesKey> view() const& noexcept;
  friend bool operator==(const SeriesKeys&, const SeriesKeys&) = default;

 private:
  std::vector<SeriesKey> keys_;
};

/// The heights known of a zero from a time on, until the next Heights.
struct Heights {
  std::optional<Time> since;  // nullopt: the agency does not say
  DatumTable table;           // may know the native datum only: a stretch with
                              // no known height, which on_datum leaves as a gap
  friend bool operator==(const Heights&, const Heights&) = default;
};

/// What one series' heights are measured from, and the heights known of it.
class Zero {
 public:
  enum class Error : std::uint8_t { empty, lacks_native, not_in_time_order };
  /// Each table knows `native`. In time order; only the first may have no since.
  static std::expected<Zero, Error> make(VerticalDatum native,
                                         std::vector<Heights> heights);
  VerticalDatum native() const noexcept;
  std::span<const Heights> heights() const& noexcept;
  bool reaches(VerticalDatum to) const noexcept;  // at some time
  friend bool operator==(const Zero&, const Zero&) = default;

 private:
  VerticalDatum native_;
  std::vector<Heights> heights_;
};

enum class Role : std::uint8_t { observed, predicted };

/// One series that a station offers, as its catalog entry lists it.
struct OfferedSeries {
  SeriesKey key;
  StationText label;  // the menu's words: "Downstream stage"
  QuantityId quantity;
  Unit unit;          // as delivered by the parser
  Role role;
  std::optional<SeriesKey> predicted_by;  // of an observed series
  std::optional<Zero> zero;               // heights only
  ValidRange days;                        // unknown and ongoing by default
  friend bool operator==(const OfferedSeries&, const OfferedSeries&) = default;
};

/// Not empty; the keys are unique; each predicted_by names a predicted series
/// of the set with the same quantity. In menu order: the first is the default.
class OfferedSet {
 public:
  enum class Error : std::uint8_t { empty, repeated_key, bad_prediction };
  static std::expected<OfferedSet, Error> make(std::vector<OfferedSeries> series);
  std::span<const OfferedSeries> view() const& noexcept;
  const OfferedSeries* find(const SeriesKey& key) const& noexcept;
  friend bool operator==(const OfferedSet&, const OfferedSet&) = default;

 private:
  std::vector<OfferedSeries> series_;
};

/// Asks for no datum: a change of datum is a change of the display.
template <PlainGauge P>
struct Request {
  StationId<P> station;
  SeriesKeys series;
  TimeRange range;
  friend bool operator==(const Request&, const Request&) = default;
};

struct Query {
  SeriesKeys series;
  QueryRange range;
  friend bool operator==(const Query&, const Query&) = default;
};

/// A new alternative of core::QueryProblem.
struct NotOffered {
  SeriesKey series;
  friend bool operator==(const NotOffered&, const NotOffered&) = default;
};
using RequestProblem = std::variant<RangeOutOfBounds, NotOffered>;

/// One series of an answer, on its native datum.
struct Answered {
  TimeSeries series;
  /// The zero that came with the data. It is newer than the catalog's, and
  /// wins; nullopt when the service sends none.
  std::optional<Zero> zero;
  /// Each value is a mean over this long ("5-minute means").
  std::optional<std::chrono::seconds> mean_over;
  friend bool operator==(const Answered&, const Answered&) = default;
};

/// By key, because a station may have two series of one quantity, which an
/// io::Part cannot hold. A key that was asked for and had no rows is absent.
using Answer = std::map<SeriesKey, Answered>;

/// `series` on datum `to`, each value by the heights of its time. Values that
/// no Heights reaches become gaps; those before the first since are also told
/// in `gaps_before`. On the native datum nothing changes.
struct OnDatum {
  TimeSeries series;
  std::optional<Time> gaps_before;
};
std::expected<OnDatum, MissingOffset> on_datum(TimeSeries series,
                                               const Zero& zero,
                                               VerticalDatum to);

}  // namespace mov::core::gauge

namespace mov::core {

template <PlainGauge P>
struct Capabilities<P> {
  StationType type;                   // one of P's, set by the catalog build
  std::optional<StationText> credit;  // the station's own, beside the network's
  gauge::OfferedSet series;
  friend bool operator==(const Capabilities&, const Capabilities&) = default;
};

template <PlainGauge P>
std::expected<gauge::Request<P>, gauge::RequestProblem> make_request(
    const StationId<P>& station, const Capabilities<P>& caps,
    const gauge::Query& query, Time now);

}  // namespace mov::core

// fetch/spec/gauge.hpp
namespace mov::fetch::gauge {

/// What a network writes of the stage that reads its data: which exchanges a
/// request needs, and how each is spelled and read. A Chunk is one exchange
/// and carries all that parse needs.
template <class W>
concept Wire = requires(const typename W::Request& request,
                        const typename W::Chunk& chunk, core::Time now,
                        const UnitOutcome<core::gauge::Answer>& outcome,
                        const Body& body, const io::ReadContext& ctx) {
  requires std::equality_comparable<typename W::Chunk>;
  { W::chunks(request, now) }
      -> std::same_as<std::expected<std::vector<typename W::Chunk>, Error>>;
  { W::next(request, chunk, outcome) }
      -> std::same_as<std::expected<std::vector<typename W::Chunk>, Error>>;
  { W::origin(chunk) } -> std::same_as<Origin>;
  { W::label(chunk) } -> std::same_as<UnitLabel>;
  { W::wire(chunk) } -> std::same_as<WireRequest>;
  { W::parse(chunk, body, ctx) }
      -> std::same_as<ParseResult<core::gauge::Answer>>;
  { W::range(request) } -> std::same_as<core::TimeRange>;
};

/// The shared rest: a WireSpec. merge joins the parts by key, in plan order
/// (at equal times the earlier part wins), and cuts them to the range.
template <Wire W>
struct Spec {
  using Request = typename W::Request;
  using Unit = typename W::Chunk;
  using Target = typename W::Chunk;
  using Parsed = core::gauge::Answer;
  using Part = core::gauge::Answer;
  using Value = core::gauge::Answer;
  static std::expected<std::vector<Unit>, Error> initial(const Request& r,
                                                         core::Time now) {
    return W::chunks(r, now);
  }
  static std::vector<Target> targets(const Request&, const Unit& unit) {
    return {unit};
  }
  static Origin origin(const Target& t) { return W::origin(t); }
  static UnitLabel label(const Request&, const Unit& u) { return W::label(u); }
  static std::expected<std::vector<Unit>, Error> next(
      const Request& r, const Unit& u, const UnitOutcome<Parsed>& outcome) {
    return W::next(r, u, outcome);
  }
  static Part into_part(Received<Parsed> received);
  static bool has_data(const Part& part) noexcept;
  static std::expected<io::Read<Value>, Error> merge(
      const Request& request, std::vector<Part> parts,
      const core::StopToken& stop);
  static WireRequest wire(const Target& t) { return W::wire(t); }
  static ParseResult<Parsed> parse(const Target& t, const Body& body,
                                   const io::ReadContext& ctx) {
    return W::parse(t, body, ctx);
  }
};

/// All that providers, the CLI and the app need of a network's fetches. Each
/// network specializes it in fetch/plan/<token>.hpp.
template <core::PlainGauge P>
struct Network;

template <class P>
concept Fetched =
    core::PlainGauge<P> and
    requires(const core::gauge::Request<P>& request,
             const core::StationId<P>& station, io::CatalogHeader header,
             std::shared_ptr<const io::Catalog<P>> current) {
      // OneStage<...> or TwoStages<...>.
      requires std::same_as<typename Network<P>::Plan::Request,
                            core::gauge::Request<P>>;
      requires std::same_as<typename Network<P>::Plan::Value,
                            core::gauge::Answer>;
      requires std::same_as<typename Network<P>::CatalogPlan::Value,
                            io::Catalog<P>>;
      { Network<P>::catalog_sources() }
          -> std::same_as<std::vector<io::wire::Target>>;
      { Network<P>::build(std::move(header)) }
          -> std::same_as<typename Network<P>::CatalogPlan::Request>;
      { Network<P>::refresh(std::move(header), std::move(current)) }
          -> std::same_as<typename Network<P>::CatalogPlan::Request>;
      // For the gate's queue and estimate.hpp.
      { Network<P>::host(station) } -> std::same_as<Host>;
      { Network<P>::cadence(request) } -> std::same_as<std::chrono::seconds>;
    };

}  // namespace mov::fetch::gauge

// providers/data_providers.hpp
namespace mov::providers {

template <fetch::gauge::Fetched P>
class GaugeProvider {
 public:
  using Stations = P;
  using Request = core::gauge::Request<P>;
  using Value = core::AtStation<core::StationId<P>, core::gauge::Answer>;

  explicit GaugeProvider(Network& network) : network_{&network} {}
  Head<Result<Value>> fetch(Request request, FetchOptions options = {});

 private:
  Network* network_;
};

}  // namespace mov::providers

// view/gauge_choice.hpp
namespace mov::view {

/// What a choice picks; a session stores it. An observed series with a
/// prediction is one row of the menu and two keys.
struct GaugeWish {
  core::gauge::SeriesKeys series;
  /// Not in the request, and same_choice ignores it. Kept, unused, while the
  /// series is no height.
  core::VerticalDatum datum;
  core::Required<DatumBy> datum_by;
  friend bool operator==(const GaugeWish&, const GaugeWish&) = default;
};

/// CoopsChoice's shape, written once. An alternative of StationChoice per
/// network.
template <core::PlainGauge P>
class GaugeChoice {
 public:
  /// The first series; `datum` where its zero reaches it, else the first of
  /// the national datum, MSL and the native one that it reaches.
  static GaugeChoice start(core::StationId<P> station, core::Capabilities<P> caps,
                           std::optional<core::VerticalDatum> datum);
  static GaugeChoice wished(core::StationId<P> station,
                            core::Capabilities<P> caps, const GaugeWish& wish);
  GaugeChoice relisted(core::Capabilities<P> caps) const;

  const core::StationId<P>& station() const& noexcept;
  const core::Capabilities<P>& caps() const& noexcept;
  GaugeWish wish() const;
  Menu series_menu() const;
  Menu datum_menu() const;  // empty for a discharge
  EditEffect choose_series(std::size_t row);
  EditEffect choose_datum(std::size_t row);

 private:
  core::StationId<P> station_;
  core::Capabilities<P> caps_;
  GaugeWish wish_;
};

/// The view's facts of a network, in view/network/<token>.hpp. Today's
/// network_table, history_table and station_type_views are made of these.
template <class P>
struct NetworkView;

// For Kartverket:
//   static constexpr NetworkInfo info{.source = ..., .label = "Kartverket",
//                                     .country = norway, .display_rank = 0};
//   static constexpr HistoryLimit history = FullHistory{};
//   static constexpr std::array types{StationTypeView{...}};

}  // namespace mov::view
```

What exists already and is used as it is: `StationId`, `GaugeStation`, `TimeSeries`, `core::shift`,
`AtStation`, `io::Catalog<P>`, `fetch::WireSpec`, `OneStage`, `TwoStages`, `view::Menu`, `DatumBy`,
`EditEffect`. `Chunk` is the spec's `Unit` and `Target` at once, so "plan and decode" of a network are
`chunks`, `next`, `wire` and `parse`.

#### What changes around it

- **One provider list.** (Until N3b view and app use `core::AppNetworks`.) `core::EveryNetwork` in `core/provider/networks.hpp` names all networks;
  `core::Networks` is the built ones of it (`P::built`, §4). `io::CatalogProviders`,
  `providers::DataProviders`, `core::ProviderRequest`, `cli::ProviderName`, and view's and app's variants
  are derived from `Networks`. Today three of them are written by hand in matching order. A provider's
  type must be complete before the list is used with `io::Catalog`.
- **Instantiations.** `Catalog<P>`, `build_layer`, the CLI's and others are instantiated explicitly, one
  line per network in shared files. They move to `src/<layer>/network/<token>.cpp`.
- **core**: `core::Query<P>` is `gauge::Query`; `gauge::NotOffered` joins `QueryProblem`.
- **io**: one read and write of `Capabilities<P>` for every plain gauge, and one of `gauge::Answer` for
  saved sessions. Session alternative `GaugePick<P>{station, wish}`; `SessionView::picked_datum`
  becomes `core::VerticalDatum`, as does `QueryState`'s. CO-OPS converts at its edge: a datum it does not
  have is its default.
- **view**: `ObservedOf<P>` once for plain gauges. `RunDatum` asks `Zero::reaches`. `includes_predictions`
  asks for a key with `Role::predicted`. `choose_datum` gives `EditEffect::display_changed`, which exists
  for NDBC's column. `same_choice` compares the keys only.
- **app**: `DerivationInputs` gets the picked datum and the catalog's zeros, so a change of datum derives
  again and fetches nothing. `SeriesNote` gets "means over 5 minutes" and "no height before 12 May 2026".

#### Comparing all stations (P19)

Read on `p6-compare-stations`. It adds four visits over the providers, and the seam answers each:

| P19 | Plain gauge |
|---|---|
| `app::host_of(GaugeRef)` | `fetch::gauge::Network<P>::host(station)` |
| `first_requests`, `estimated_samples` | `initial()` of the plan's first spec (and 1 for a second stage); range over `cadence()` |
| `measured_alone` drops CO-OPS' prediction | the same key set without the predicted keys |
| `PairQuestion::answers`, `same_series` | `same_choice` above: a run on another datum asks nothing again |

Each `ObservedOf<P>::has_datum` must be true only if the table reaches the run's datum, so gauges
with an unknown zero are left out before anything is fetched. P19 should be merged before N3b starts, else N3b
must redo these visits.

**No queue behind one slow host** (from N2's review). The job has a few lanes and takes its tasks in order, and
the gate lets one or two exchanges run at a host. With a run over Queensland and the UK all lanes could wait for
Queensland while the UK stands idle. So a lane takes the first task of the queue whose host has fewer than
`max_in_flight` lanes at work, and a task whose host is full stays in its place. If all that is left is for full
hosts, the lane rests until another ends. This extends what P19 does for a host that pauses, and replaces nothing
in the gate. It belongs to **N3b** (`app/all_stations_job.cpp`); with today's networks it changes little, so P19
need not wait for it. Test: two hosts, one that never answers; the other's tasks all end.

#### A network only on demand

Japan's rivers would need it (§3.8), and no other network here. It lands in N3a **only if the owner asks for that
network**. It can also come later without touching the others, as the member has a default:

```cpp
struct NetworkFacts {
  // ... as above, then:
  /// Set: this network is asked only when the user opens one of its gauges.
  /// The text says so to the user, and why.
  std::optional<std::string_view> on_demand = std::nullopt;
};
```

The text: "Japan's river service asks not to be read automatically. Its gauges load one at a time, when you open
them." What follows from it, each from the one fact and none by the network's name:

| Where | What it does |
|---|---|
| Compare all stations | `all_stations_plan` gives the pair the outcome `LeftOut{source}` and no task. Before Compare the dialog warns: "12 stations are left out", and the text; each row says "Open this station to compare it" |
| A session | opens with the gauge shown by name and a button "Load"; nothing is asked until it is pressed. Values saved in the session are drawn |
| A model run's station paired with such a gauge | Details shows the pair with the same "Load" |
| Refresh | only of the gauge in view, by its button; no timer, no "Refresh all" |
| Station list | from the release's snapshot; the app never refreshes it |
| CLI | one station a call; more, or a run, is an error with the text |

**A surface is a series' zero, not a station's.** Today a chart axis (`view/axis_key.hpp`, `StationDatum`) and the
residual (`view/series_ops.cpp`) take two series of one station on `STND` or `CD` as one surface. With two zeros
at a station (the UK's `Stage` and `Downstream Stage`, GeoNet's two sensors, Japan's observed and predicted levels)
that puts them on one axis and subtracts one from the other. N3a gives both the series' zero as the identity
(`core::gauge::surface_of`, in `view::SeriesInput` and `ShownSeries`), with a test for each: two zeros, two axes,
and no residual. The residual is refused in `view::display_series`, which alone knows both series' zeros; it is
refused too for a plain gauge's pair of which one surface is missing. N3b fills in the `surface` of a plain
gauge's series. Two zeros shifted to one national datum share the axis and have a residual again.

### 2.4 Ids, escaping, file names

Written once, for every network:

- **Id.** `StationId<P>::make` trims, then applies the network's `canonical` and `valid_id`. Inner spaces
  stay. A new id rule allows printable characters only, no comma, and at most 80 bytes.
- **URL.** A plan puts raw text in `io::wire::Composed`; `providers/url.cpp` encodes it. That gives `%20`
  for a space, never `+`, and `%2B` for a plus. `,`, `:` and `/` are not encoded there, so a path segment
  with a `/` (`SU37/63`) needs the encoder to escape `/` inside a segment: N2 or N3a, with a test.
- **CLI.** `--station` splits at commas today, and `--series` will. That works for every network, since no id
  and no series key holds a comma; the catalog build drops one that does. The shell's quotes are the only
  quoting.
- **File names.** For an id, each byte outside `[A-Za-z0-9_-]` becomes `~` and two hex digits:
  `uk_ea-SU37~2F63`. Different ids so give different names, and today's names do not change. Over 96 bytes,
  the first 87, `~`, and eight hex digits of the id's FNV-1a hash. An id with both capitals and small letters
  gets the hash too, since Windows and macOS take `Ab` and `aB` for one file. This replaces the `static_assert` in
  `view::catalog_stem`. It lands in N3a as a function of `core`, so the CLI has it too.

### 2.5 File formats

One minor bump each, landed once with the shared work, for the datum tokens, the general picked datum and
the gauge block: station catalog, series JSON, station netCDF, sessions (D115). No release has gone out,
so this minor can hold the tokens of all ready networks at once (§4), and of a cleared one until 5.0. The
netCDF `vertical_datum` attribute takes the new tokens; the IOOS compliance check must still pass.

### 2.6 Map, panel, settings, attribution

- **Colours** may repeat between countries (D113). IOOS needs a fourth US colour: start from violet
  (`#7b3fb5` light, `#b98cf0` dark) with the glyph `sensors`. The values are a proposal; the contrast
  test decides. Elsewhere: coast networks take the CO-OPS blue and `waves`, river networks the USGS
  green and `water_drop`. PEGELONLINE and the UK, which have both, take green.
- **Data panel: regions** (owner). The top level is a region in place of a country: **North America**
  (Canada, United States), **Europe**, **Australia and New Zealand**, **Japan**, and International last. The home
  region comes first, and in it the home country. It appears
  once networks of a second region are installed. Under it a network row names its country when the region
  has more than one, and networks are ordered by country, then rank. The filter still finds a country by
  name. A region's eye shows or hides all its networks. On first run only the home region is on (D122), so
  a US user sees IOOS and Canada and nothing else new. Package N0.
- **Overlapping markers.** Nothing new on the map. Copies at one point already get the "+2" label and
  the Stations-here card (D154, D161), and the card names each row's network. The rows of IOOS'
  copies add "copy of NOAA CO-OPS", from the station's credit.
- **Attribution.** A "Data sources" list in Settings › About, one row per network from
  `NetworkFacts`: credit, licence, link. Details shows a one-line credit under the chart, with the station's
  own where it has one (IOOS' institution, Victoria's owner).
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
  NDBC gauges**; 89 are not copies: 35 Everglades, 32 Hohonu,
  9 CDIP, 13 others. All 669 show: a gauge in two networks shows in both (owner).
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

England only; the network row names the United Kingdom, the network label says "Environment Agency (England)".

- **Service** `https://environment.data.gov.uk/flood-monitoring`, JSON, no key.
- **Station list** `id/stations?parameter=level` (4,255) and `?parameter=flow` (354). Drop stations with
  no position, closed ones and groundwater: about 3,590 level stations. Three have arrays where a text or
  number belongs: take the first element. `measures` may be one object or an array.
- **Id rule** `stationReference`, 1 to 18 printable ASCII characters. Twenty have a space, `/` or `.`
  (`SU37/63`), escaped as §2.4 says. An empty one is dropped.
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
  3,600 pages once, slowly. `Downstream Stage` has a zero of its own: whether the page gives its height too is
  to be checked, and without one it stays on its gauge zero. Default: Ordnance Datum if reachable, else
  gauge zero.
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
  is inside the 31 days at times: it is the height's `since`, and earlier values are not
  shifted.
- **History** 31 days, `KeepsDays{31}`. An older range is an empty array.
- **Predictions** None as data (the tide curves are pictures).
- **Errors** 404 with a JSON message.
- **Licence** DL-DE Zero 2.0: no credit required. Credit WSV anyway, with "unverified raw data".

### 3.4 Kartverket

Built: `docs/networks/kartverket.md`. What N3a found to be otherwise than was written here: the first day of a
gauge's record needs a request for each gauge, so it stays unknown; the service's own shift to NN2000 differs
from the height that it publishes by 0.4 to 0.7 cm, and the published one is used.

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
  refuses programs. So: **gauge zero, no conversion**: a gauge is drawn
  beside a run, without statistics.
- **Errors** unknown station 404 `not found`; no data: 200 with `"data":[]`.
- **Licence** CC BY 3.0 NZ. Credit GeoNet as its data policy words it.

**Rivers: none in 5.0.** There is no open national service, and only one council states an open licence for its
river data. So that nobody starts again:

- **Hawke's Bay** states CC BY 4.0 on its time series page, for data of a Hilltop server
  (`data.hbrc.govt.nz/Envirodata/EMAR.hts`). The server's gateway answered 522 each of the three times it was
  asked on 1 and 2 January 2027 (UTC). If it comes back it is a small network of its own. Hilltop is XML, reads
  `%20` but not `+`, gives times as New Zealand Standard Time without saying so, and reports errors in a 200.
- **Greater Wellington, Northland, Southland, Taranaki, Marlborough, Gisborne, West Coast** have servers that
  answer, and no published licence for the feed that I could find. Out.
- **Waikato**: its terms want written consent for environmental data. Out.
- **Horizons, Tasman, Nelson, Otago** did not answer. **Canterbury** wants a sign-up, **Auckland** has a
  disclaimer page first, **Bay of Plenty** was not reached. None was looked at further. Out.
- **NIWA**'s station data are not open for commercial use (search); **LAWA** has no API that I found. Out.

**Missing against NOAA and USGS:** rivers; predictions; a national datum; GeoNet's record starts in 2022 or
later.

### 3.6 Australia

Three states publish river levels under an open licence, and two of them tides. Each is its own network and
is labelled with its state. There is no national one.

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
- **Datum** LAT, as the site pages say. Two sites (Boigu, Tewantin) differ from their own prediction by about
  1.5 m; they are left out. Karumba has every row twice: accept equal repeats.
- **History** 7 days: `KeepsDays{7}`. Yearly archive files exist for some 70 gauges, but only part can be
  asked by site, and each needs a mapping. Later work.
- **Predictions** yes, for the same 7 days only.

**South Australia** (`sa_water`, "Water Data SA"). `https://water.data.sa.gov.au`, an Aquarius WebPortal.

- **Terms.** The page footer says CC BY 4.0, as does the entry "Real-Time Water Data" on data.sa.gov.au.
  `robots.txt` is empty. The footer's Disclaimer is that of sa.gov.au: no warranty, and nothing against
  programs. The export form shows an "Export URL" with the words "This URL can be copied and used to download
  the data directly for easier automatic exporting" (probed). That address is what we use.
  The portal's JSON address (`/api/v1/export/`) answered "restricted to Administrators": **not used, not to
  be tried again**. The form's CSV needs no sign-in.
- **Station list** A POST to `/Data/Data_List`, the request of the portal's own List page: one per parameter
  (47 discharge, 23 water level, 24 tide height), all rows on one page. JSON with id, name, position and the
  first and last time of each data set; 820 kB for all three, 1 to 5 s each. It is the page's address and not
  a published one. So the app never asks it: only the maintainer's snapshot build does, once a release, and
  this network's list is not refreshed in between.
- **Count**, with data in the last week, field visits left out: 245 river stations (239 with level, 149 with
  discharge, 143 with both) and 18 tide stations. Four of the 18 are sea gauges (Venus Bay, Robe, Stenhouse Bay,
  Cowell), three of them since November 2025 only. The other 14 stand in the Coorong and at the Murray
  barrages, and go back to 1976.
- **Id rule** `[A-Z0-9-]`, at most 9 characters (`A5030502`). Types `sa_water.river`, `sa_water.tide_gauge`.
- **Series** The key is the data set's name without `@<station>`: `Water Level.Best Available--Continuous`. A
  station has several for one sensor. Take the first of: Best Available--Continuous, Best Available, Telem,
  Master. `--Secondary` and `--Downstream` are series of their own. Drop Field Visits, hourly means,
  ratings and calculated totals. Discharge in ML/day is converted.
- **Request** `/Export/DataSet?DataSet=<key>@<station>&DateRange=Custom&StartTime=&EndTime=&Timezone=0&...`,
  CSV. **Without `DateRange=Custom` the two times are ignored and the last 7 days come back** (probed): check
  that the first row is inside the range. The end is inclusive. One request a calendar year: 5-minute values
  of a year are 105,000 rows, 760 kB compressed, 9 s. A tide gauge at 1 minute is five times that, so by quarter.
- **Values** m and m³/s, named in the heading line. UTC with `Timezone=0`; the station's own is +09:30 all
  year. Each has a grade code, an approval level, qualifiers and an interpolation type. I saw grades 1 and 30
  and approval 900 and found no list of what they mean: draw all, and say "may be unchecked".
- **Freshness** 5 to 90 minutes old. **History** the whole record, some from the 1930s.
- **Datum** Gauge zero (`stnd`). "Elevation" has no datum and is not used. **Nine River Murray stations also have
  a daily level series with "(mAHD)" in its name**: these are offered on `ahd`, beside the continuous one.
  Nothing else says what its zero is. The Coorong gauges read close to sea level and may be on AHD, but the
  portal does not say so, and we do not guess.
- **Errors** HTTP 200 always. An unknown data set gives the heading without a name; an empty range gives the
  heading with a name and no rows.
- **Limits** none found. The form refuses too many data sets at once; we ask for one.

**Victoria** (`vic_rivers`). `https://data.water.vic.gov.au/WMIS/cgi/webservice.exe`, Hydstra, the protocol of
Queensland. (`/cgi/` redirects there with a broken address: use this one.)

- **Terms.** The site's Copyright page: sharing and reusing what the
  website provides is encouraged, all of it under CC BY 4.0, except pictures and "content supplied by third parties". Credit:
  "© State of Victoria (Department of Energy, Environment and Climate Action)". `robots.txt` allows all. This
  is the site that holds the data, so it goes before the catalogue entries, which disagree. Each answer
  names the station's owner (`org_name`): **the build keeps the stations of the State's department only**,
  which is how the exception is kept. How many that leaves is not known.
- **Station list** `get_db_info` on `site`, type `VIR`, active: 962 numbers of 6 digits with positions, one for
  each place; the types for groundwater are others. Then `get_variable_list` with `datasource`
  `PUBLISH` in lots of 200, for the variables, first and last times. Keep level (100.00) with data in the last
  60 days. The site speaks of "approximately 900 surface water sites"; **how many are live I could not count**,
  because of the limit below.
- **Request** `get_ts_traces`, `datasource` `PUBLISH` (marked "available for release", archive and telemetry
  joined): level `100.00` to `100.00` in m, discharge `100.00` to `140.00` in m³/s. At Murchison on the
  Goulburn: 15-minute values, the newest under two hours old, the record from 1881. By year: 35,000 rows,
  1.6 MB, 5 s. Times at +10:00 all year.
- **Limit** After 1.5 MB in 24 s the answer was an error, 221: "over your limit of 150.0", a rate per hour.
  So: one request at a time, 5 s apart; 221 becomes `fetch::RateLimited` with a pause of 60 s. A model run
  against many gauges over a year will be slow here, and the estimate of P19 should say so. The refresh reads the
  lots with a minute between them. I stopped asking when this came.
- **Quality codes** come with their meaning in each answer. 151 and above is poor data, which the site itself
  does not draw: a gap. Code 3 is telemetry, unchecked; its text says
  "must not be archived", which I read as a note to the agency's own staff. An export should carry the code.
- **Datum** gauge zero. `elevdatum` is empty at every station.

**Western Australia tides**: after 5.0. Text files in a public bucket, one per gauge, about 25 current ones:
5 minutes, cm, AWST, `-9999`, "LAT, 2.608 m below benchmark HG 7". The one opened ended on 30 September
2026, so they serve hindcasts only. The department's page puts coastal data under CC BY 4.0, and in another
section forbids changing "the Information"; that section is written for charts. Read it again before
starting, and leave it out if the doubt stays.

**Out**, and why:

- **Bureau of Meteorology.** The widest source (2,828 river stations reporting), but its site answered with a
  block: it "does not support web scraping", and automated means "should stop". It wants a registered
  service, and the licence differs by station. No request goes to bom.gov.au from anyone, tests included.
- **New South Wales**: WaterNSW blocked the request. Manly Hydraulics Laboratory has no open feed I could
  confirm.
- **Tasmania**: a page of conditions must be accepted before the data. We do not step around it.

**Missing against NOAA and USGS:** New South Wales, Tasmania and Western Australia; a national datum, but for
nine daily series; tides outside Queensland and South Australia. Predictions are Queensland's only, for the last 7
days.

### 3.7 Canada

**Rivers and lakes: Environment and Climate Change Canada** (`eccc`), the Water Survey and its partners.

- **Service** MSC GeoMet, `https://api.weather.gc.ca`, OGC API Features, GeoJSON, no key.
- **Terms** "Environment and Climate Change Canada Data Services End-use Licence" 2.1.1: any use, commercial
  too, with the credit **"Data Source: Environment and Climate Change Canada"** and a link to the licence
  (`https://eccc-msc.github.io/open-data/en/licence/`). The usage policy asks to be told from 86,400 requests a
  day, wants a User-Agent with a meaning, and no `no-cache` headers (the app sets none). `robots.txt` shuts
  crawlers out of `/collections/*/items`; it points to that policy, and the documentation shows programs how to
  use these addresses, so I read it as meant for search engines.
- **Station list** `collections/hydrometric-stations/items?REAL_TIME=1&limit=10000`: one answer, 2,627 stations,
  all active. It does not say what a station measures. That comes from one hour of `hydrometric-realtime` for
  all stations (21,079 rows, three pages): 1,764 stations sent data, 1,733 level, 1,166 discharge, 1,135 both.
  The build takes three hours from different days. A station not seen in any keeps both series, and an empty
  answer then says "no data".
- **Id rule** `STATION_NUMBER`, two digits, two capitals and three capitals or digits (`01AD004`, and one
  `08HDX05`). One type, `eccc.river`, labelled "River or lake": the service does not tell them apart.
- **Request** `hydrometric-realtime/items?STATION_NUMBER=&datetime=<from>/<to>&sortby=DATETIME&limit=10000`,
  with `properties=` for the five fields we read and `skipGeometry=true`. Values come every 5 minutes, so 30
  days are some 8,900 rows: one request. If `numberReturned` is below `numberMatched`, follow the `next` link.
- **Values** `LEVEL` in m, `DISCHARGE` in m³/s (the units stand in the same data's CSV, not in the JSON). `null`
  is missing. `DATETIME` is UTC; `DATETIME_LST` is not read. The newest value was an hour old.
- **Flags** `LEVEL_SYMBOL_EN`, `DISCHARGE_SYMBOL_EN`. For daily values they are A partial day, B ice, D dry, E
  estimated, R revised (doc). Draw all but D, which is a gap, and count them in the note: ice makes the
  discharge an estimate. Live data are provisional: that is the network's caution.
- **Datums** `VERTICAL_DATUM` is free text, 65 spellings, and the level is a height above it:

  | The text | Stations | We offer |
  |---|---|---|
  | assumed or arbitrary | 2,041 | gauge zero |
  | "Geodetic Survey of Canada Datum", alone, in French, or "1928" | 219 | `cgvd28` |
  | the same with a local adjustment, an extension or "approximate" | 210 | gauge zero |
  | "Canadian Geodetic Vertical Datum 2013" | 5 | `cgvd2013` |
  | other (a lake, a utility, a US survey) | 58 | gauge zero |
  | empty | 94 | gauge zero |

  A local adjustment may differ from CGVD28 by an amount that nobody gives, so such a gauge is not compared with
  a run. The series' label carries the agency's words ("Level, above Lake Winnipeg Datum (1986)"). The parser
  has a list of the exact texts that count; a new spelling is gauge zero. There are no offsets, so no
  conversion.
- **History** 30 days, `KeepsDays{30}`. **Later:** `hydrometric-daily-mean` goes back decades (at Edmundston to
  1968, 18,899 rows, two requests) and ends some months ago (April 2026). Worth having as a series "daily means"
  after 5.0; the seam has `mean_over` for it.
- **Predictions** none.
- **Errors** an unknown station is HTTP 200 with no features. A malformed time is HTTP 500 `query error (check
  logs)`: it is our bug, and is not tried again.

**Out: Canada's tides** (Canadian Hydrographic Service, IWLS). The service is open to read, but its licence
forbids giving the data to third parties. The app exports files that people pass on, so this is not ours to
build. The owner has decided. IOOS and CO-OPS do not fill the gap.

**Missing against NOAA and USGS:** tides, predictions, records beyond 30 days, and a national datum at more than
nine of ten gauges.

### 3.8 Japan

Japan is a region of its own in the Data panel.

**Tides: Japan Meteorological Agency** (`jma_tides`).

- **Terms** 公共データ利用規約 1.0 (Public Data Licence; `https://www.jma.go.jp/jma/kishou/info/coment.html`): any use
  with the source named, "出典：気象庁ホームページ" and the page's address; who processes the data must say so, and must not
  show the result as the agency's. We shift heights to TP and change units, so the credit ends with "processed
  by MetOceanViewer". The page also points to the law that wants a permit for those who issue forecasts. We show
  JMA's own published tide table and compute none.
- **Station list** `https://www.data.jma.go.jp/kaiyou/db/tide/genbo/station.php?year=<y>`: HTML, 70 stations in
  2026, with code, name (Japanese only), position in degrees and minutes, height of the zero in cm, and remarks.
  Only the maintainer's build and the app's refresh read HTML, never a user's request for data. The names in
  Latin letters stand on each station's page.
- **Id rule** two characters, `[A-Z][A-Z0-9]` (`TK`, `B3`). One type: `jma_tides.tide_gauge`.
- **Request** one file a month, a fixed-column text of 31 lines, 1.6 kB (probed). All under
  `https://www.data.jma.go.jp/kaiyou/data/db/tide/`:

  | File | Holds |
  |---|---|
  | `genbo/<yyyy>/<yyyymm>/hry<yyyymm><stn>.txt` | final values, April 1997 to (now) November 2026 |
  | `sokuho/<yyyymm>/z_hry<yyyymm><stn>.txt` | preliminary values of the months after |
  | `suisan/txt/<yyyy>/<stn>.txt` | the tide table, hourly, a year a file, 18 kB; 2011 to 2027 are listed |

  A chunk is a month. A 404 for the final file means "not final yet": `next` then asks for the preliminary one.
  A year is 12 requests; 30 years are some 360, three minutes at our limit.
- **Values** 24 columns of 3 characters, cm, then year, month, day, code, and high and low waters, which are not
  read. **Times are JST (+09:00) all year**, so the first hour of a month is 15:00 UTC of the day before. Blank
  is missing; a negative number fills its column.
- **Hourly and smoothed.** The agency's filter takes out all with a period under about 3 hours: seiches,
  tsunami, waves. So the series is named "Water level (hourly, smoothed)", in the menu, the legend and the
  exports, and the caution says that short peaks are not in it. A run's storm peak may rightly stand above it.
- **Preliminary** values come around noon of the next day, and may change until about the 20th of the next
  month. The note says from when values are preliminary. At Tokyo the newest was five days old on 2 January.
- **Datum** Heights are above the gauge's own zero (観測基準面). Its height is given for the year, and **it changes,
  also within a year**: on a day in 2012 for a gauge that was moved, in June 2026 for nearly all (new national
  levelling), at Ayukawa from -290.8 cm in 2011 to -237.9 cm now. So the heights are `Heights` with a `since`
  (§2.3). The build reads the tables of all years (30 requests); where two differ, the station's own page shows
  each month's height (Tokyo: -188.4 in May 2026, -188.1 in October), and the remarks give the day. If only the
  month is known, that month has no height and is a gap on TP. The app's refresh reads this year's table, and
  the page of a station only if its height is new.
- **Which are on TP.** JMA says "TP, but at some islands the Survey's own height or mean sea level", and names
  them only in old tables (1999). Today's remarks name one: Noto, on mean sea level 2020–2024.
  So: **55 gauges on TP**; Noto on `msl`; **14 island gauges keep their own zero**, until N16 finds
  today's statement (Okada, Miyakejima, Chichijima, Minamitorishima, Tanegashima, Amami, Naha, Minamidaito,
  Ishigaki, Yonaguni, Fukue, Hitakatsu, Saigo, Sado).
- **Predictions** yes, for 2011 to the end of 2027 (only 2027's file was opened). They have a zero of their own
  (潮位表基準面; Tokyo -114.1 cm), so pair and observation meet on TP only (§2.3, rule 4). Heights per year from
  `suisan/station.php`.
- **Errors** 404. The HTML pages answer a month they do not have with the newest one, without a word: another
  reason to read only the files.

**Rivers: Ministry of Land, Infrastructure, Transport and Tourism, 水文水質データベース: not recommended.**

- **Terms** allow it: no permit is needed, under the same licence.
- **The site's requests.** The page 利用上の注意 (`https://www1.river.go.jp/attention`): the site is made for "the
  general public with an ordinary browser", and "please refrain from regular collection of data with tools",
  since it loads the server. The bulk download page: please refrain from "downloading large amounts repeatedly
  and from automatic fetching (by robot)". Neither forbids programs outright, and one gauge at a user's click is
  not regular collection. But an app on many desks is a tool, and each copy of it asks.
- **The path.** No documented service and no file with an address. The site is a script application. Its
  download takes a CSRF token, posts a job, asks every second whether it is done and then fetches an archive. To
  drive that from the app is to play the browser, which is what the page asks not to do, and it breaks with the
  next release of the site. I made nine requests for its pages and scripts, some seconds apart, started no
  download and stopped there. Whether the page of a single station has something simpler I did not find out.
- **What it would give** (from the site's pages): level, rain and discharge; 10-minute values of the last week,
  marked provisional; checked values later.
- **So**: leave it out of 5.0, and offer no scraped substitute. The owner has left it out for now. Should it return, N17 starts with the
  single station's page, and §2.3 has what "only on demand" needs.

**Missing against NOAA and USGS:** rivers; values more often than hourly; anything of today.

## 4. Work packages

Sizes: S one sitting for an agent, M a few, L several with a review round between.

| # | Package | Size | After | Reviewers |
|---|---|---|---|---|
| N0 | Data panel: region level in place of countries, the five regions of §2.6, `JP` in `country_table` (view, app, ui); shown by tests until N3b brings a second region | M | | architecture-clarity-reviewer (lead), uncle-bob-martin |
| N1 | Datums: new enumerators, `DatumTable` without MSL, labels | M | | ben-deane (lead), sean-parent, jason-turner |
| N2 | Origins as rows, 404 meanings, XML scanner, NDBC moved onto it | M | | neckbeard-nate (lead), bryce-lelbach |
| N3a | The seam in core, io, fetch, providers and CLI, **with Kartverket**; the one provider list; ids and file names (§2.4); format minors; datums `ahd`, `tp`, `cgvd28`, `cgvd2013`; a pause begun by a body and the time of the next data (§2.2); identity of all ready networks | L | N1, N2 | ben-deane (lead), neckbeard-nate, bryce-lelbach |
| N3b | The seam in view, app, session and ui, **with Kartverket and PEGELONLINE**; general picked datum; lanes by host (§2.3) and the words of an early Refresh (§2.2); tests that read the tables; `adding-a-network.md` rewritten | L | N3a, P19 | architecture-clarity-reviewer (lead), ben-deane, uncle-bob-martin, bryce-lelbach |
| N4 | Data sources list, credits in Details and exports | S | N3b | architecture-clarity-reviewer, uncle-bob-martin |
| N7 | **UK Environment Agency: the acceptance test of the seam** | M | N3b | neckbeard-nate (lead), bryce-lelbach, conor-hoekstra, architecture-clarity-reviewer |
| N15 | Canada: rivers and lakes | S | N7 | neckbeard-nate (lead), bryce-lelbach, conor-hoekstra |
| N16 | Japan: tides and predictions, with the heights since 1997 | M | N7 | same |
| N8 | IOOS | M | N7 | same |
| N9 | GeoNet | S | N7 | same |
| N10 | Queensland and Victoria rivers (Hydstra): one parser, two networks | M | N7 | same |
| N11 | South Australia: CSV export, station list by POST, choice of series | M | N7 | same |
| N12 | Queensland tides (CKAN) | S | N7 | same |
| N13 | Western Australia tides, after 5.0 | S | N7 | same |
| N17 | Japan: rivers. **Left out for now** (owner); would come with §2.3's "only on demand" | M | N16 | same |
| N14 | End: schemas and docs checked, package size, live tests | S | each release group | architecture-clarity-reviewer, documentation-reviewer, prose-editor |

N5 and N6 (Kartverket, PEGELONLINE) are now part of N3a and N3b. N11 and N12 were the New Zealand councils and
the Bureau, which are dropped; the numbers now stand for other work.

N10 has one file more than the template: `io/json/hydstra.cpp`, which both its networks use.

**N1 is built.** A `DatumTable` stays one zero's heights; one per
series, and the times they hold from, are N3a's `Zero` around it. N3a relies on two things that §2.1 already
gives: `from_heights(native, {})` makes a table that knows only `native`, and `comparable_across_stations`
is false for `cd`.

**No made-up network.** The provider lists are closed, so a fake one in `tests/` cannot enter them.
Kartverket proves the lower half (datums, predictions, XML, chunks). PEGELONLINE proves the upper half with
what Kartverket lacks: two types, two quantities, cm and m, gauges without a national datum, a height with a
first day. The UK then proves that the seam holds.

**Acceptance (N7).** The UK branch changes its own files, and no other:
`git diff --name-only <base>` lists only names of the template below. Each exception is a defect of N3,
fixed on `p6-joint` first. N8 to N13, N15 and N16 start after N7.

### Files of one network

N3b puts this table, filled in for Kartverket, in `adding-a-network.md`. That page is the brief for the
agents of N7 to N16, so it is N3b's work and not the end's.

| File | Holds |
|---|---|
| `core/provider/<token>.hpp` | id rule, `NetworkFacts`, `plain_gauge`, `built` |
| `io/wire/<token>.hpp`, `.cpp` (JSON: `io/json/<token>.cpp`) | URLs, parsers of data, catalog and error bodies |
| `fetch/plan/<token>.hpp`, `fetch/<token>_plan.cpp` | `Chunk`, the `Wire`, the catalog's spec, `gauge::Network<P>` |
| `view/network/<token>.hpp` | the view's row (N3b) |
| `src/<io, providers, view, app, cli>/network/<token>.cpp` | the explicit instantiations |
| `tests/io/test_<token>.cpp`, `tests/fetch/test_<token>.cpp`, `tests/providers/live_<token>.cpp` | tests |
| `tests/io/fuzz_<token>.cpp`, `tests/fixtures/io/<token>/` | fuzz target, recorded bodies |
| `data/stations/<token>.json.gz` | the snapshot |
| `docs/networks/<token>.md` | the API's notes, moved from §3 |

### What N3 lands in advance

Eleven branches that each add an enumerator, a table row and a glyph collide in every one of those files, and
the icon font is binary. So N3 lands these for all eleven ready networks (Kartverket, PEGELONLINE, UK, Canada,
Japan's tides, IOOS, GeoNet, both of Queensland, Victoria, South Australia), N3a its layers and N3b its own:

- `DataSource` and `StationType` with their tokens, and the schemas' enums. N1 has the
  datums but four, which N3a adds (§2.1);
- the origin rows, with host limits (§2.2);
- the map's layers, `view::CatalogLayer` and its table. It stays one table, because its order is the order
  of drawing. Its checks, and the map, skip the layers of a network that is not built;
- the files of the table above, empty or nearly so, with their lines in the CMake lists, in the includes of
  `core/provider/networks.hpp` and in `EveryNetwork`;
- colours, glyphs, `icons.txt`, and the font made from it.

`static constexpr bool built = false` keeps a network out of `core::Networks`, and so out of every menu,
list and command. The network's branch sets it to true. Readers treat the token of a network that is not
built as they do an unknown one. Two steps go by token: CMake takes each
`data/stations/<token>.json.gz` there is (a test wants one for every built network), and
`update_station_snapshot.sh` asks the CLI for the names (`metocean-data stations networks`).

As built, CMake also takes the sources `json/<token>.cpp`, `wire/<token>.cpp`, `<token>_plan.cpp` and
`network/<token>.cpp`, and the tests and fuzzers, that exist (`cmake/Networks.cmake`), so N3a made only these files for a network that is not
built: `core/provider/<token>.hpp` and an empty `fetch/plan/<token>.hpp`, which `fetch/plan/networks.hpp`
includes.

Tests that write out rows today (`test_shell.cpp`, `test_station_layers.cpp`, the search chips) take their
expected rows from the tables. One test with literal rows stays, for the order of countries and networks. It
covers `EveryNetwork`, built or not, so that no network's branch changes it.

A later network (Western Australia, or Japan's rivers) gets the same by one commit on `p6-joint`.

### Merging

1. One network at a time, into `p6-joint`. Before its merge a branch is rebased on `p6-joint` and the gates
   are run again on the result.
2. A fix to shared code is its own commit on `p6-joint`, reviewed there, never inside a network's branch. The
   other branches get it by rebasing.
3. Order: N7, then N15 and N16, then N9, N10, N11, N12, N8 as they are ready. A network that is not ready for
   5.0 keeps `built = false`.

**Side by side:** N1 and N2 share no file. N4 and N7 after N3b. N8 to N12, N15 and N16 after N7, each in its own
worktree.

**Tests, every network:** the parser on recorded answers, trimmed to a few rows: a normal one, an empty
one, each error body, a missing value, a daylight-saving change where times are local. A fuzz target per
parser. A plan test at each limit. A catalog build from a cut station list that holds the odd cases named
in §3. One live test. No fixture holds a personal name or address: some answers carry contact emails
(Kartverket's, Western Australia's); cut them.

**Shared tests (N3a, N3b):** a table without MSL, both ways; two series of one quantity with different zeros; a
change of datum that fetches nothing; values before the first `since` as gaps, and two heights in one range; one
request for an observed series and its prediction; an id with a space and a slash through URL, CLI, file name
and session; a session with a plain gauge saved and opened; an older reader, and one where the network is not
built, skipping the new tokens; the scanner against nesting, entities and cut input; a range partly and wholly
before a `KeepsDays` limit.

## 5. Not verified

- LINZ's pages refused programs; what is said of them comes from search excerpts.
- How long GeoNet accepts as one range beyond a year, and whether it has a rate limit.
- UK: whether every `stageScale.datum` is on Ordnance Datum.
- UK: whether the station page gives the height of a downstream stage's zero.
- IOOS: how many of the 890 datasets have observed levels, and not only predictions.
- South Australia: what the grade codes and approval levels mean; the zero of any gauge but the nine daily series;
  whether the address of the station list is stable.
- Victoria: how many gauges are live, and how many belong to the State's department; what exactly the limit
  counts, and whether compressed answers count less.
- Canada: that "Geodetic Survey of Canada Datum" without a year always means CGVD28; what the level and discharge
  symbols look like in live data (none was set in the hour looked at, 21,079 rows).
- Japan's tides: the datum of 14 island gauges today; whether JMA has a limit on requests; how late the
  preliminary files run (the newest value seen was five days old, over New Year).
- Japan's rivers: the address behind a single station's page, units, zero height (零点高), history, station count. I
  stopped before them (§3.8).

## 6. Decided by the owner

- A gauge in two networks shows in both, so all 669 IOOS stations show.
- The Data panel groups networks by region: North America, Europe, Australia and New Zealand, Japan. The home
  region comes first, and the home country first in it.
- Canada's rivers and Japan's tides are built, after the UK. Canada's tides are not.
- Japan's rivers are left out for now. No dependable way to fetch one gauge was found: the download is a form with
  a token and a queue, and the site asks for no collection by tools (§3.8).
- Nobody writes to an agency. What an agency's published terms do not allow is not built.
- No request goes to bom.gov.au or linz.govt.nz. When any site answers with a block or a request to stop, we
  stop for that site at once.

Open, with what happens without an answer:

1. **"Australia" in 5.0 is Queensland, Victoria and South Australia.** *Recommendation:* name the three states in
   the panel and the release notes. *Without an answer:* that.
