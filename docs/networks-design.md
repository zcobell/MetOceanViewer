# New gauge networks: design

Status: **design** (2027-01-01), revised after its architecture review. Adds gauges of the US (IOOS), the
UK, Germany, Norway, Australia and New Zealand before 5.0. The checklist of files a network touches is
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
| IOOS (`ioos`) | water level | 669, of which 89 are not copies (§3.1) | years, varies | as published | ready |
| GeoNet (`geonet`) | tide level (New Zealand) | 22 | since 2022-10-30 at the latest | gauge's own zero | ready |
| Queensland (`qld_rivers`, `qld_tides`) | river level and discharge; tide level and predictions | 174; about 50 | decades; 7 days | own zero; LAT | ready |
| NZ councils (`nz_councils`) | river level and flow | about 500 flow sites on 7 servers | decades | own zero | licences open |
| Western Australia (`wa_tides`) | tide level | about 25 | to about 3 months ago | LAT | later |
| BoM Water Data Online (`bom`) | river level and discharge, all Australia | 2,828 reporting | decades | own zero | **needs BoM's word** |

Three things decide the shape of the work:

1. The app's datum table cannot hold a station that has a gauge zero and a national datum but no mean
   sea level. Most of the new stations are like that. This changes first (§2.1).
2. Every network now has its own hand-written menu, session entry and CLI entry. Nine more of those is
   too much. The new networks share one path (§2.3), and each then needs only
   files of its own (§4).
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

A "plain gauge" network offers, per station, a short list of series, each on a datum of its own. That
describes all nine networks here. CO-OPS, USGS and NDBC keep their own code.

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
   `OfferedSeries` has its own `Zero`: native datum, table, and the first day the table holds for.
3. **`cd` is resolved by the network's parser.** Only it knows which words of its agency mean chart
   datum. `cd` is converted only through the table of the same series. It is not comparable across
   stations, so `view::RunDatum::of` gives none for it and a run on `cd` is never matched to a gauge. If
   an agency says its chart datum is LAT (Queensland), the parser gives `lat`.
4. **A request carries no display datum.** The app compares requests to decide whether to fetch again
   (`query.hpp`). The answer comes on the native datum. The shift happens on the pool, where the series
   are derived for the chart (`app/displayed.cpp`, `core::gauge::on_datum`). Statistics and exports take
   the shifted series; the CLI calls the same function.
5. **Where the heights come from.** From the answer if it brings a `Zero`, which is newer; else from the
   catalog entry. In the UK the height is only on the station page, so its plan is
   `fetch::TwoStages`: the page first, its heights bound into the request of the readings.
6. **A request names a set of keys.** An observed series and its prediction go in one request
   (D160), and Queensland's one body is not fetched twice. What the user sees as one row of the menu is
   one set of keys.
7. **Chunks are the network's plan.** The rules differ: 365 days and a check of the last time
   (Kartverket), 90 days (councils), calendar years (IOOS), whole days plus `latest` (GeoNet). Shared
   code joins the parts, cuts them to the range and turns an empty one into a gap. Nothing else.
8. **Every visit names its cases.** A visit over `StationChoice`, `ProviderRequest` or `RawSeries` has
   one branch constrained by `core::PlainGauge`, and no `auto` branch. A network that fits none does
   not compile.

#### The declarations

A scratch copy of this listing passed GCC 14 against the headers of 9455508b, together with a one-stage
network (Kartverket's shape) and a two-stage one (the UK's). Left out here: `[[nodiscard]]`, `constexpr`, the
deleted `&&` overloads, includes, and private constructors.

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
/// Not empty, UTF-8, no control characters, at most 128 bytes.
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

/// What one series' heights are measured from, and the heights known of it.
class Zero {
 public:
  /// `heights` are above `native`, and may be none. `since`: the first day
  /// (UTC) they hold for; nullopt when the agency does not say.
  static std::expected<Zero, DatumTableError> make(
      VerticalDatum native, std::span<const DatumHeight> heights,
      std::optional<std::chrono::sys_days> since);
  VerticalDatum native() const noexcept;
  const DatumTable& table() const& noexcept;
  std::optional<std::chrono::sys_days> since() const noexcept;
  friend bool operator==(const Zero&, const Zero&) = default;

 private:
  VerticalDatum native_;
  DatumTable table_;
  std::optional<std::chrono::sys_days> since_;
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

/// `series` on datum `to`. Values before zero.since() become gaps, and
/// `gaps_before` says so; on the native datum nothing changes.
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

- **One provider list.** `core::EveryNetwork` in `core/provider/networks.hpp` names all networks;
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
- **view**: `ObservedOf<P>` once for plain gauges. `RunDatum` asks `Zero::table()`. `includes_predictions`
  asks for a key with `Role::predicted`. `choose_datum` gives `EditEffect::display_changed`, which exists
  for NDBC's column. `same_choice` compares the keys only.
- **app**: `DerivationInputs` gets the picked datum and the catalog's zeros, so a change of datum derives
  again and fetches nothing. `SeriesNote` gets "means over 5 minutes" and "no height before 12 May 2026".

#### Comparing all stations (P19)

Read on `p6-compare-stations`. It adds four visits over the providers, and the seam answers each:

| P19 | Plain gauge |
|---|---|
| `app::host_of(GaugeRef)` | `fetch::gauge::Network<P>::host(station)`; the councils have a host each |
| `first_requests`, `estimated_samples` | `initial()` of the plan's first spec (and 1 for a second stage); range over `cadence()` |
| `measured_alone` drops CO-OPS' prediction | the same key set without the predicted keys |
| `PairQuestion::answers`, `same_series` | `same_choice` above: a run on another datum asks nothing again |

Each `ObservedOf<P>::has_datum` must be true only if the table reaches the run's datum, so gauges
with an unknown zero are left out before anything is fetched. P19 should be merged before N3b starts, else N3b
must redo these visits.

### 2.4 Ids, escaping, file names

Written once, for every network:

- **Id.** `StationId<P>::make` trims, then applies the network's `canonical` and `valid_id`. Inner spaces
  stay. A new id rule allows printable characters only and at most 80 bytes.
- **Id with a source** (councils): `<council>:<site>`, the form `tide::station_namespace` checks for
  Harmonics. The council token is `[a-z][a-z0-9-]{0,31}`; the first colon ends it; the site may hold more.
- **URL.** A plan puts raw text in `io::wire::Composed`; `providers/url.cpp` encodes it. That gives `%20`
  for a space, never `+`, and `%2B` for a plus. `,`, `:` and `/` are not encoded there, so a path segment
  with a `/` (`SU37/63`) needs the encoder to escape `/` inside a segment: N2 or N3a, with a test.
- **CLI.** `--station` splits at commas today. For CO-OPS, USGS and NDBC that stays. For a plain gauge the
  option takes one id and may be repeated, since site names may hold commas; the same for `--series`. The
  shell's quotes are the only quoting.
- **File names.** For an id, each byte outside `[A-Za-z0-9_-]` becomes `~` and two hex digits:
  `uk_ea-SU37~2F63`. Different ids so give different names, and today's names do not change. Over 96 bytes,
  the first 87, `~`, and eight hex digits of the id's FNV-1a hash. This replaces the `static_assert` in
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
- **Data panel.** The country level appears by itself once a second country is installed. On first run
  only the locale's country is on (D122), so a US user sees IOOS and nothing else new.
- **Overlapping markers.** Nothing new on the map. Copies at one point already get the "+2" label and
  the Stations-here card (D154, D161), and the card names each row's network. The rows of IOOS'
  copies add "copy of NOAA CO-OPS", from the station's credit.
- **Attribution.** A "Data sources" list in Settings › About, one row per network from
  `NetworkFacts`: credit, licence, link. Details shows a one-line credit under the chart, with the station's
  own where it has one (IOOS' institution, the council).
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

England only; the country row says "United Kingdom", the network label says "Environment Agency (England)".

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
  is inside the 31 days at times: it is `Zero::since`, and earlier values are not
  shifted.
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
  another. Ny-Ålesund has no NN2000. Fetch on CD; the
  app shifts. Default NN2000, else MSL.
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
  refuses programs. So: **gauge zero, no conversion**, until a table is confirmed (§6).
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
| Gisborne | answers, http | 45 | has "conditions of use" (search); page refuses programs |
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
  §2.4 has the rules.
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
  each station (search). **We should not ship this without BoM's word** (§6).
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
| N3a | The seam in core, io, fetch, providers and CLI, **with Kartverket**; the one provider list; ids and file names (§2.4); format minors; identity of all ready networks | L | N1, N2 | ben-deane (lead), neckbeard-nate, bryce-lelbach |
| N3b | The seam in view, app, session and ui, **with Kartverket and PEGELONLINE**; general picked datum; tests that read the tables; `adding-a-network.md` rewritten | L | N3a, P19 | architecture-clarity-reviewer (lead), ben-deane, uncle-bob-martin, bryce-lelbach |
| N4 | Data sources list, credits in Details and exports | S | N3b | architecture-clarity-reviewer, uncle-bob-martin |
| N7 | **UK Environment Agency: the acceptance test of the seam** | M | N3b | neckbeard-nate (lead), bryce-lelbach, conor-hoekstra, architecture-clarity-reviewer |
| N8 | IOOS | M | N7 | neckbeard-nate (lead), bryce-lelbach, conor-hoekstra |
| N9 | GeoNet | S | N7 | same |
| N10 | Queensland rivers (Hydstra) and tides (CKAN) | M | N7 | same |
| N11 | NZ councils (Hilltop): Wellington first, then a row each | L | N7, licences | same, plus ben-deane for the server table |
| N12 | BoM rivers (KiWIS; Waikato can reuse it) | M | N7, BoM's answer | same |
| N13 | Western Australia tides | S | N7 | same |
| N14 | End: schemas and docs checked, package size, live tests | S | each release group | architecture-clarity-reviewer, documentation-reviewer, prose-editor |

N5 and N6 (Kartverket, PEGELONLINE) are now part of N3a and N3b. The other numbers stay.

**N1 is being built now. Nothing in it must change.** A `DatumTable` stays one zero's heights; one per
series, and the day it holds from, are N3a's `Zero` around it. N3a relies on two things that §2.1 already
gives: `from_heights(native, {})` makes a table that knows only `native`, and `comparable_across_stations`
is false for `cd`.

**No made-up network.** The provider lists are closed, so a fake one in `tests/` cannot enter them.
Kartverket proves the lower half (datums, predictions, XML, chunks). PEGELONLINE proves the upper half with
what Kartverket lacks: two types, two quantities, cm and m, gauges without a national datum, a height with a
first day. The UK then proves that the seam holds.

**Acceptance (N7).** The UK branch changes its own files, and no other:
`git diff --name-only <base>` lists only names of the template below. Each exception is a defect of N3,
fixed on `p6-joint` first. N8 to N13 start after N7.

### Files of one network

N3b puts this table, filled in for Kartverket, in `adding-a-network.md`. That page is the brief for the
agents of N7 to N13, so it is N3b's work and not the end's.

| File | Holds |
|---|---|
| `core/provider/<token>.hpp` | id rule, `NetworkFacts`, `plain_gauge`, `built` |
| `io/wire/<token>.hpp`, `.cpp` (JSON: `io/json/<token>.cpp`) | URLs, parsers of data, catalog and error bodies |
| `fetch/plan/<token>.hpp`, `fetch/<token>_plan.cpp` | `Chunk`, the `Wire`, the catalog's spec, `gauge::Network<P>` |
| `view/network/<token>.hpp` | the view's row |
| `src/<io, providers, view, app, cli>/network/<token>.cpp` | the explicit instantiations |
| `tests/io/test_<token>.cpp`, `tests/fetch/test_<token>.cpp`, `tests/providers/live_<token>.cpp` | tests |
| `tests/io/fuzz_<token>.cpp`, `tests/fixtures/io/<token>/` | fuzz target, recorded bodies |
| `data/stations/<token>.json.gz` | the snapshot |
| `docs/networks/<token>.md` | the API's notes, moved from §3 |

### What N3 lands in advance

Nine branches that each add an enumerator, a table row and a glyph collide in every one of those files, and
the icon font is binary. So N3 lands these for all seven ready networks (Kartverket, PEGELONLINE, UK, IOOS,
GeoNet, both of Queensland), N3a its layers and N3b its own:

- `DataSource` and `StationType` with their tokens, and the schemas' enums. N1 has the datums;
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
`update_station_snapshot.sh` asks the CLI for the names.

Tests that write out rows today (`test_shell.cpp`, `test_station_layers.cpp`, the search chips) take their
expected rows from the tables. One test with literal rows stays, for the order of countries and networks. It covers `EveryNetwork`, built
or not, so that no network's branch changes it.

The councils, BoM and Western Australia get the same by one commit on `p6-joint` when they are cleared.

### Merging

1. One network at a time, into `p6-joint`. Before its merge a branch is rebased on `p6-joint` and the gates
   are run again on the result.
2. A fix to shared code is its own commit on `p6-joint`, reviewed there, never inside a network's branch. The
   other branches get it by rebasing.
3. Order: N7, then N9, N10, N8 as they are ready. N11 to N13 do not hold 5.0 back. A network that is not
   ready keeps `built = false`.

**Side by side:** N1 and N2 share no file. N4 and N7 after N3b. N8 to N10 after N7, each in its own worktree.

**Tests, every network:** the parser on recorded answers, trimmed to a few rows: a normal one, an empty
one, each error body, a missing value, a daylight-saving change where times are local. A fuzz target per
parser. A plan test at each limit. A catalog build from a cut station list that holds the odd cases named
in §3. One live test. No fixture holds a personal name or address: some answers carry contact emails
(Kartverket's, Western Australia's); cut them.

**Shared tests (N3a, N3b):** a table without MSL, both ways; two series of one quantity with different zeros;
a change of datum that fetches nothing; values before `since` as gaps; one request for an observed series and
its prediction; an id with a space, a slash and a comma through URL, CLI, file name and session; a
session with a plain gauge saved and opened; an older reader, and one where the network is not built, skipping
the new tokens; the scanner against nesting, entities and cut input; a range partly and wholly before a
`KeepsDays` limit.

## 5. Not verified

- The LINZ and BoM documentation pages refused programs; those facts come from search excerpts.
- Whether `https` works for BoM and for the councils reached by http.
- How long GeoNet accepts as one range beyond a year, and whether it has a rate limit.
- UK: whether every `stageScale.datum` is on Ordnance Datum.
- UK: whether the station page gives the height of a downstream stage's zero.
- IOOS: how many of the 890 datasets have observed levels, and not only predictions.
- Hilltop quality codes, and the time zone at councils other than Wellington.

## 6. Questions for the owner

Answered:

- **IOOS copies.** A gauge in two networks shows in both, so all 669 show until told otherwise.
- **BoM and the councils.** The owner sends the letters; the drafts are not in the repository. Until an
  answer, nobody sends a request to bom.gov.au or linz.govt.nz, for a probe, a fixture or a live test. Without
  one, BoM is not built, and only councils with a stated licence ship: that is Hawke's Bay, whose server was
  down.

Open:

1. **Is Queensland alone enough to say "Australia" in 5.0?** *Recommendation:* yes, if the panel and the
   release notes say Queensland. *Without an answer:* that.
2. **GeoNet heights.** *Recommendation:* ship on the gauge's own zero, and ask GeoNet and LINZ by letter for
   the height of each zero. *Without an answer:* own zero, drawn beside a run but without statistics.
