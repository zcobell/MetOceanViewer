# Adding a gauge network

**A network of plain gauges needs far less below the view**: the files of the table "Files of one network"
in `networks-design.md` §4, with Kartverket as the example, and `built = true`. This page still holds for the
view, the app and the user interface, and for a network with a data model of its own.

**What a plain gauge's files must do**, beside what the compiler asks for:

- The test `test_built_gauges.cpp` of io, fetch, providers and cli calls every entry point of every built network. A
  file with a wrong name is not in the build: then that test does not link, and the linker names the
  function and the network. It needs `tests/fixtures/io/station_catalog/<token>.json`, a catalog with a
  few stations.
- A parser takes the station that was asked for and refuses another's answer. It gives an error, never "no
  data" and never a silent gap, for what it knows and cannot read.
- "Too many requests" in the body of a 200 is `ServiceError::rate_limited`, and the origin's row says
  `limits_in_body = true`.
- What one request can ask for is a type of the io part that only checked ranges make
  (`wire::kartverket::DataWindow`), on the service's own time steps. A `Chunk` holds it, and `wire()` cannot fail.
- A plan gives `UnknownSeries` for a key it does not know. `CatalogWire::max_stations` is some times the number of stations
  the network has.
- A height always has a zero: `Zero::unknown(native)` where the agency does not publish its height.
- One test goes from recorded answers to a value on each datum, with numbers checked by hand
  (`tests/fetch/test_kartverket.cpp`).

What a new observation network (BoM, ECCC, PEGELONLINE, ...) edits, layer by layer, in the
order a build meets them. Decision 105 made the provider lists the single source of truth:
the variants, tuples and loops over the providers are derived from them, so most of the app
follows without an edit. This page lists what does not follow.

Each line says what catches a missing edit:

- **[compile]**: the build fails, with a message that names the fix.
- **[test]**: a test fails (named).
- **[unchecked]**: nothing fails. Review it by hand.

The two lists are `io::CatalogProviders` (`src/io/include/mov/io/station_catalog.hpp`) and
`providers::DataProviders` (`src/providers/include/mov/providers/data_providers.hpp`). Every
network is in both: it has a catalog and it serves data. A static_assert in
`data_providers.hpp` keeps them in step. The order of the lists is free: a new network may go
anywhere. Nothing shows or stores it: files and settings name a provider by its token, never
by its place.

Research on the candidate networks is in `research/gauge-networks.md`.

## 1. Owner decisions first

- A new provider is a **minor** change to every file format that names providers (plan
  decision 115): the station catalog (`station-catalog.md` §9), series JSON
  (`series-json.md` §7), station netCDF (`station-netcdf.md` §13) and sessions
  (`session-format.md` §7). Bump the minor of each format the network appears in. Older readers skip the new provider's tokens and
  blocks; they do not refuse the file.
- Station-type tokens are network-qualified (plan decision 116): `<network token>.<name>`,
  so the new network's `water_level` is `bom.water_level`, beside `noaa_coops.water_level`.

## 2. core

1. **[compile]** `core::DataSource`: an enumerator and its row of `data_source_tokens`
   (`src/core/include/mov/core/station.hpp`), in enumerator order. The token is the station
   netCDF `station_provider` value and the catalog's `provider` value.
2. **[compile]** The provider type, `core::provider::<Name>` (`station.hpp`), with its id
   rule (`StationId<P>`), and its `Capabilities<P>` (`provider/capabilities.hpp`).
3. **[compile]** `core::ProviderRequest` (`provider/query.hpp`): one alternative, at the
   place of the network in `DataProviders`.
4. **[compile]** Station types: `StationType` enumerators, `is_last` and `source_of`
   (exhaustive switches), the rows of `station_type_table` with tokens
   `<network token>.<name>` (`provider/station_type.hpp`), and `station_types(caps)` for the
   new capabilities.

## 3. io

5. **[compile]** `io::CatalogProviders`: the entry.
6. **[compile]** The catalog block name: a row of `block_names`
   (`src/io/include/mov/io/detail/station_catalog_text.hpp`).
7. **[compile]** The catalog's capability read and write: `<name>_of` and its `caps_of`
   overload (`src/io/json/station_catalog_read.cpp`), and `check_caps` and `append_block`
   (`src/io/station_catalog_write.cpp`).
8. **[compile]** The explicit instantiations of `Catalog<P>`, `choose_catalog` and
   `accept_refresh` (`src/io/station_catalog.cpp`). A missing one is a link error naming
   the function.
   **[compile]** The station in a session file: an alternative of `io::NetworkChoice` and of
   `StationPick`, `SessionStation` and `AnsweredStation` (`session.hpp`), its `choice_in`
   (`src/io/json/session_values.cpp`), its `answered_in` (`src/io/json/session_data.cpp`) and its
   `PickMembers` (`src/io/session_write.cpp`).
   A new entry of `CatalogProviders` does not compile without a `choice_in`, nor a new
   alternative without its `PickMembers`.
   **[compile]** The network's origins (`src/io/include/mov/io/wire/origin_table.hpp`): for each
   server an `Origin` enumerator, its name in `is_last`, and a row of `origin_table`. The row has
   the base URL, the name in messages, the host's limits (`in_flight`, `spacing`), what a 404 and a
   400 mean (`NotFound`, `BadRequest`) and how often the service has new data (`update_interval`).
   The request gate, the error texts and the cache read it; nothing else needs an edit. The server
   must answer over https. `credential` is for the user's USGS key, which goes to the USGS API only.
   Static_asserts there check the row.
   **[unchecked]** With `NotFound::read_body` the parser also gets 404 bodies: it returns
   `Absent` for "no data" and the service's refusal otherwise (`Body::status` says which it reads).
   With an `update_interval`, the provider's `fetch` passes its `FetchOptions` on to
   `fetch_as_asked` (`data_providers.cpp`), as the others do: that keys a request for the latest
   data by its span, so the same question is not sent twice within the interval.
9. **[unchecked]** The provider's wire parsers (`src/io/wire/`), with their fixtures, fuzz targets
   and tests (house rule: every parser gets a test). XML is read with `detail::xml::Scanner`. An
   element that is not wanted is passed over with its `skip()`. An id that may hold a `/` goes in
   `Composed::segments`, not in `path`. A quantity outside the registry is generic, and the chart
   gives each station its own pane for it unless the series names a datum. A generic quantity that
   cannot be a height goes in `core::detail::datum_free_tokens` (`quantity.hpp`), after a check of
   the network's official description of it.
   A datum that core has not: an enumerator at the end of `VerticalDatum` with its token, its
   `label` and its answer in `comparable_across_stations` (`datum.hpp`); `view::datum_choices` if it
   is comparable (**[compile]**); and, like a provider token, the docs and schemas of item 10, whose
   tests compare the lists.
10. **[unchecked]** The format docs and schemas that list provider tokens:
    `station-catalog.md` §4 and §6 and `schemas/station-catalog-v1.schema.json` (the
    `provider` enum and the block), `series-json.md` §4 and `schemas/series-v1.schema.json`
    (`provider`), `station-netcdf.md` §5 (`station_provider`), `session-format.md` §3.4 and
    `schemas/session-v1.schema.json` (a definition, and the lists of stations). Bump each minor
    (§1).

## 4. fetch and providers

11. **[unchecked]** The request plan and its spec (`src/fetch/<network>_plan.cpp`,
    `spec_<network>.cpp`), verified against the network's current official documentation
    (CLAUDE.md).
12. **[compile]** The provider class (`data_providers.hpp`) with `Station`, `Request` and
    `Value`, and its entry in `providers::DataProviders`. The static_asserts there check
    that it is a `Fetcher`, that `ProviderRequest` and `CatalogProviders` follow the list,
    and that no two providers serve one request type.
13. **[compile]** The catalog build, a specialization `Build<P>`, and the explicit
    instantiations of `CatalogBuilder::fetch`, `CatalogStore::load` and
    `CatalogStore::refresh` (`src/providers/catalog.cpp`). A missing instantiation is a
    link error.
14. **[test]** The compiled-in snapshot: `data/stations/<token>.json.gz`, its resource line
    in `src/providers/CMakeLists.txt`, and the name map of
    `tools/update_station_snapshot.sh` (`snapshot_name`). A missing snapshot fails the
    catalog store's tests at run time, not the build.
15. **[test]** Live tests (`mov_add_test(... LIVE ...)`) and recorded cassettes of the API.

## 5. view

16. **[compile]** A row of `view::network_table` (`src/view/include/mov/view/network_table.hpp`)
    at the place of the network in `CatalogProviders`: its label in the Data panel, the
    toasts and the log; its `country` (of the agency that runs it, or `International{}`;
    plan decision 113), with a row of `country_table` (`country.hpp`), its name and its
    region, for a country's first network, unless it has one; and its `display_rank`, its
    place among that country's networks in the Data panel, the search's chips and Settings'
    Data sources (`display_order`), unique within the country. The static_asserts beside the
    table check the country and the rank, and one in `tests/view/test_state_keys_constexpr.cpp`
    that its settings keys can be saved. A second region's network makes the Data panel
    show its region level. A country outside every region needs a new `Region`: the
    enumerator, and its cases in the three switches beside it, which the compiler asks for.
    The rows of `country_table` count, not the networks: a region's second country there
    makes its networks' rows name theirs, before that country has a network. Where the region has
    several countries the row names the network's own, so the label need not; it has about
    200 px at the body size before it is cut short ("Environment Agency (England)" fits;
    `tests/ui/test_network_tree.cpp` checks the planned networks).
17. **[compile]** The map layer: a `CatalogLayer` enumerator, a case of `is_last`, and a row
    of `catalog_layer_table` (`station_layer.hpp`) with its marker and its types. The
    static_assert there checks that each row's source is a network and its types are that
    network's.
18. **[compile]** The types' rows of `station_type_views` (`type_visibility.hpp`): label and
    default visibility.
19. **[compile]** The explicit instantiation of `build_station_payload`
    (`src/view/station_payload.cpp`); and the list in `catalog_stem` (`src/view/export.cpp`),
    after a check that a file name can hold the network's ids as they are.
20. **[unchecked]** The network's query and display, written per provider because each
    network's menus differ: `view::StationChoice` and its menu, the value-to-series visit in
    `app::derive_display`, what counts as another parameter for its chart
    (`app::chart_subject`), and the `NotOffered` words (`to_message.cpp`,
    `details_words.cpp`), and why the Parameter field has no menu (`Query::parameterNote`).
    Each is a visit with no catch-all, so the build names each place once the network has a
    request type; what it shows is unchecked. `view::source_of(StationChoice)` maps the new
    choice to its network, for the Range field and the history limit.
    If the choice is made from the network's catalog, as CO-OPS' is, give `view::start_choice`,
    `view::start_member` and what relists them that catalog too, beside `app::choice_catalog`.
    Two places then still compile and are wrong: `Query::on_catalog_installed` returns for every
    source but CO-OPS, and `CompareSet::on_catalog_installed` returns while CO-OPS has no catalog.
    A network whose series must be asked for first, as USGS' are, needs its own
    `CompareSet::adopt` and `Query::adopt`.
    A session keeps the choice as an alternative of `view::SavedChoice` (`saved_answer.hpp`), with
    what makes the same request in `view::same_choice`. A choice whose menus come later carries its
    wish.
    **[compile]** An `ObservedOf<P>` (`observed_choice.hpp`): what a model run is compared with
    here. For each quantity and time it says whether a gauge offers it, from the catalog entry
    (`catalog_knows` is false where no entry can tell), and what choice asks for it, on which datum
    (docs/phase6-design.md §3.4). Where the entries give dates, a gauge without data at the time is
    `NotThen`; `has_datum` says whether it has the heights on a run's datum then; a last day shortly before the catalog's own is that of a series that still reports. A product that is a prediction is not an observation: it is asked for as `PredictedTide`, and only where the user compares a run with the tide (D160).
21. **[compile]** A row of `view::history_table` (`history_limit.hpp`): how far back the
    network's data go (`FullHistory`, `KeepsDays` or `BeginsOn`), from the provider's own
    documentation. The Range calendar, the typed dates and the note on a carried range take
    their limit and its words from it. A table of its own, not a column of `network_table`,
    for now.
22. **[test]** The Parameter menu's groups: each `view::MenuRow` of the network's menu has a
    `group`, with the rows of one group together (`view::groups_contiguous`, a static_assert
    or test beside the other menu tables). A series with no recent data is `dormant` and in
    the last group, hidden until asked.

## 6. app

23. **[compile]** The explicit instantiations of `build_layer`, `build_layer_on_pool`
    (`provider_layer.cpp`), `StationLayers::install` (`station_layers.cpp`),
    `CatalogRefresher::refresh` (`catalog_refresher.cpp`), and both functions of
    `search_fold.cpp` (`search_index_of` and the station's fold). Each missing one is a link
    error.
24. **[unchecked]** Provider-specific code under `if constexpr (std::same_as<P, Usgs>)` (the
    USGS key, its id alias in search, `active` in the payload) is correct by default: a new
    network takes the general branch. Check that it should.

## 7. ui

25. **[test]** A color in `MapPalette.qml` (`sources`, light and dark, keyed by the token), its
    alias in `Tokens.qml` (`readonly property color <name>`), and a row of `Tokens.sourceStyles`
    keyed by the token, with its glyph.
    `tests/ui/test_tokens.cpp` fails without the row, and checks every row's color for
    contrast on both basemaps (WCAG 3:1) and that the networks of one country have
    different colors (decision 113). Tests that state the tree's literal rows or totals
    need the new network's: `tests/ui/test_shell.cpp` (the Data panel),
    `tests/app/test_station_layers.cpp` (`row_of`'s rows) and the chips in
    `tests/view/test_search_scope_constexpr.cpp`.
26. **[test]** The glyph in `src/ui/qml/design/icons.txt`, then
    `tools/subset_icons.py` (the font subset and `Icons.qml` are committed; hook
    `icon-font`).
27. **[unchecked]** The About text in `SettingsDialog.qml`, which names the networks, and
    any key setting the network needs.

## 8. CLI

28. **[compile]** `cli::ProviderName` (`src/cli/include/mov/cli/network_command.hpp`, whose
    spellings, such as `coops`, differ from core's tokens), the `FetchTarget`,
    `StationsList` and `StationsShow` variants, and their parsing in `network_args.cpp`.
29. **[compile]** The explicit instantiations in `src/cli/` (`station_list.cpp`,
    `selection.cpp`, `qt/runner.cpp`).
30. **[unchecked]** `cli.md`: the provider, its products and `--type` names.

## 9. Docs

31. **[unchecked]** `providers-design.md`: the network's API notes and test rows.
32. **[unchecked]** The plan's decision for the network, and its phase line.
