# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 Zach Cobell

mov_add_test(
    mov_io_tests
    SOURCES
        test_netcdf_library.cpp
        test_error.cpp
        test_read.cpp
        test_read_chain.cpp
        test_text.cpp
        test_text_file.cpp
        test_atomic_file.cpp
        test_key_file.cpp
        test_cf_time.cpp
        test_projection.cpp
    CONSTEXPR_SOURCES test_cf_time_constexpr.cpp
    LIBRARIES mov::io
)

# The projection tests tell mov::io where this build's proj.db is
# (MOV_PROJ_DB, found by src/io/CMakeLists.txt in the PROJ install).
if(MOV_PROJ_DB)
    get_filename_component(MOV_TEST_PROJ_DATA_DIR "${MOV_PROJ_DB}" DIRECTORY)
    set_source_files_properties(
        test_projection.cpp
        PROPERTIES COMPILE_DEFINITIONS "MOV_TEST_PROJ_DATA_DIR=\"${MOV_TEST_PROJ_DATA_DIR}\""
    )
else()
    message(
        WARNING
        "proj.db not found under ${PROJ_DIR}: the projection tests that need a "
        "database will fail unless $MOV_PROJ_DATA names its directory."
    )
endif()

# The locale-independence tests need de_DE.UTF-8 (the dev image and CI
# generate it). With the option on they fail, rather than skip, when it is
# missing; MOV_REQUIRE_LOCALES=1 in the environment does the same at run time.
if(MOV_REQUIRE_LOCALES)
    target_compile_definitions(mov_io_tests PRIVATE MOV_REQUIRE_LOCALES=1)
endif()

mov_add_fuzz_test(fuzz_parse_double SOURCES fuzz_parse_double.cpp LIBRARIES mov::io CORPUS io/parse_double)
mov_add_fuzz_test(fuzz_line_cursor SOURCES fuzz_line_cursor.cpp LIBRARIES mov::io CORPUS io/line_cursor)
mov_add_fuzz_test(
    fuzz_parse_cf_time_units
    SOURCES fuzz_parse_cf_time_units.cpp
    LIBRARIES mov::io
    CORPUS io/parse_cf_time_units
)

# ADCIRC ASCII output and the HWM file.
mov_add_test(
    mov_io_model_text_tests
    SOURCES
        test_model_number.cpp
        test_table_error.cpp
        test_adcirc_station_file.cpp
        test_adcirc_ascii.cpp
        test_hwm_file.cpp
        test_hwm_golden.cpp
        test_throughput.cpp
    LIBRARIES mov::io
)
if(MOV_PROJ_DB)
    set_source_files_properties(
        test_adcirc_station_file.cpp
        PROPERTIES COMPILE_DEFINITIONS "MOV_TEST_PROJ_DATA_DIR=\"${MOV_TEST_PROJ_DATA_DIR}\""
    )
endif()

# Replaces the global operator new to count allocations: its own executable.
mov_add_test(mov_io_alloc_tests SOURCES test_adcirc_allocation.cpp LIBRARIES mov::io)

mov_add_fuzz_test(
    fuzz_parse_adcirc_ascii
    SOURCES fuzz_parse_adcirc_ascii.cpp
    LIBRARIES mov::io
    CORPUS io/parse_adcirc_ascii
)
mov_add_fuzz_test(
    fuzz_parse_adcirc_station_file
    SOURCES fuzz_parse_adcirc_station_file.cpp
    LIBRARIES mov::io
    CORPUS io/parse_adcirc_station_file
)
mov_add_fuzz_test(fuzz_parse_hwm_csv SOURCES fuzz_parse_hwm_csv.cpp LIBRARIES mov::io CORPUS io/parse_hwm_csv)

# Sessions (docs/session-format.md): gzip in pieces, the lines, the format.
mov_add_test(
    mov_io_session_tests
    SOURCES
        test_gzip_pieces.cpp
        test_line_source.cpp
        bench_session.cpp
        test_session.cpp
        test_session_growth.cpp
        test_session_laws.cpp
        test_session_series.cpp
        test_session_schema.cpp
    LIBRARIES mov::io ZLIB::ZLIB nlohmann_json::nlohmann_json
)
target_compile_definitions(mov_io_session_tests PRIVATE MOV_TEST_REPO_DIR="${PROJECT_SOURCE_DIR}")
# session_text.hpp: the words of the format, which a test pins to its version.
target_include_directories(mov_io_session_tests PRIVATE "${PROJECT_SOURCE_DIR}/src/io")
# The text and, for an input that starts as gzip, the packed bytes.
mov_add_fuzz_test(fuzz_session SOURCES fuzz_session.cpp LIBRARIES mov::io CORPUS io/session MAX_LEN 1048576)
# A line, by the JSON parser and without it.
mov_add_fuzz_test(fuzz_session_series SOURCES fuzz_session_series.cpp LIBRARIES mov::io CORPUS io/session_series)
if(TARGET fuzz_session_series)
    target_include_directories(fuzz_session_series PRIVATE "${PROJECT_SOURCE_DIR}/src/io")
endif()

# IMEDS and CSV.
mov_add_test(
    mov_io_text_formats_tests
    SOURCES
        test_imeds.cpp
        test_imeds_format.cpp
        test_csv_export.cpp
        test_daily_text_formats.cpp
        test_text_helpers.cpp
        test_civil_time.cpp
    LIBRARIES mov::io
)
mov_add_fuzz_test(fuzz_parse_imeds SOURCES fuzz_parse_imeds.cpp LIBRARIES mov::io CORPUS io/imeds)

# ---- the netCDF wrapper (core-design.md section 4) --------------------------
#
# mov_nc_fixtures writes the test files with netCDF-C itself, independent of
# mov::io. mov_io_netcdf_tests may include the wrapper's private headers
# (src/io/netcdf/). On Linux it is linked with --wrap so that every
# nc_open/nc_create/nc_close/nc_abort is counted (and nc_sync, nc_close and
# remove can be observed or made to fail), and a listener fails any test
# case that ends with a netCDF id open (v4 leaked ids on its error paths).
# Other linkers have no --wrap; there the counting tests skip.
find_package(netCDF CONFIG REQUIRED)

# The fixtures also call HDF5 directly (sabotage_hdf5_dataset), so they link
# it themselves: with static libraries netCDF brings it along, with the
# shared ones (vcpkg's x64-windows) it does not.
find_package(hdf5 CONFIG REQUIRED)
if(TARGET hdf5::hdf5-shared)
    set(mov_hdf5_target hdf5::hdf5-shared)
else()
    set(mov_hdf5_target hdf5::hdf5-static)
endif()

add_library(mov_nc_fixtures STATIC support/nc_fixtures.cpp support/nc_counts.cpp)
target_include_directories(mov_nc_fixtures PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/support")
target_link_libraries(mov_nc_fixtures PUBLIC netCDF::netcdf PRIVATE ${mov_hdf5_target} mov::options mov::warnings)
target_compile_features(mov_nc_fixtures PUBLIC cxx_std_23)
mov_enable_static_analysis(mov_nc_fixtures)

mov_add_test(
    mov_io_netcdf_tests
    SOURCES
        test_nc_attributes.cpp
        test_nc_call.cpp
        test_nc_file.cpp
        test_nc_hostile.cpp
        test_nc_limits.cpp
        test_nc_masking.cpp
        test_nc_name.cpp
        test_nc_paths.cpp
        test_nc_read.cpp
        test_nc_regression.cpp
        test_nc_typed.cpp
        test_nc_write.cpp
    CONSTEXPR_SOURCES test_nc_constexpr.cpp
    LIBRARIES mov::io mov_nc_fixtures
)
target_include_directories(mov_io_netcdf_tests PRIVATE "${PROJECT_SOURCE_DIR}/src/io/netcdf")
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    target_sources(mov_io_netcdf_tests PRIVATE support/nc_wrap.cpp)
    target_compile_definitions(mov_io_netcdf_tests PRIVATE MOV_TEST_NC_WRAP=1)
    target_link_options(
        mov_io_netcdf_tests
        PRIVATE
            "LINKER:--wrap=nc_open,--wrap=nc_create,--wrap=nc__create,--wrap=nc_close,--wrap=nc_abort,--wrap=nc_sync,--wrap=remove"
    )
endif()

# ---- ADCIRC netCDF station output and D-Flow FM history files ----------------
#
# The fixtures are written at test time with netCDF-C itself
# (support/model_fixtures.cpp, in mov_nc_fixtures). The [legacy] tests read the
# 4 MB ADCIRC files of the legacy tree and skip when it is absent.
target_sources(mov_nc_fixtures PRIVATE support/model_fixtures.cpp)

mov_add_test(
    mov_io_model_netcdf_tests
    SOURCES measure_adcirc_netcdf.cpp test_adcirc_netcdf.cpp test_adcirc_real.cpp test_dflow.cpp test_station_groups.cpp
    LIBRARIES mov::io mov_nc_fixtures
)
target_compile_definitions(mov_io_model_netcdf_tests PRIVATE MOV_TEST_REPO_DIR="${PROJECT_SOURCE_DIR}")
if(MOV_PROJ_DB)
    target_compile_definitions(mov_io_model_netcdf_tests PRIVATE MOV_TEST_PROJ_DATA_DIR="${MOV_TEST_PROJ_DATA_DIR}")
endif()

# The model readers close their file on every path (needs the --wrap shims).
target_sources(mov_io_netcdf_tests PRIVATE test_model_nc_handles.cpp)

# ---- the v5 station netCDF format --------------------------------------------
#
# mov_station_nc_canonical holds the canonical files of docs/station-netcdf.md
# section 9, written with mov::io; the golden CDL tests and the
# format-compliance job (station_nc_fixtures + tools/check_cf.py) share it.
# The header dumper and the raw editor are in mov_nc_fixtures (netCDF-C only).
target_sources(mov_nc_fixtures PRIVATE support/nc_header_dump.cpp)

add_library(mov_station_nc_canonical STATIC support/station_nc_canonical.cpp)
target_include_directories(mov_station_nc_canonical PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/support")
target_link_libraries(mov_station_nc_canonical PUBLIC mov::io PRIVATE mov::options mov::warnings)
target_compile_features(mov_station_nc_canonical PUBLIC cxx_std_23)
mov_enable_static_analysis(mov_station_nc_canonical)

mov_add_test(
    mov_io_station_netcdf_tests
    SOURCES
        test_station_netcdf_golden.cpp
        test_station_netcdf_read.cpp
        test_station_netcdf_validation.cpp
        test_station_netcdf_write.cpp
    LIBRARIES mov::io mov_nc_fixtures mov_station_nc_canonical
)
# The station readers look EPSG codes up; the listener points mov::io at
# this build's proj.db before the run (support/proj_data_listener.cpp).
target_sources(mov_io_station_netcdf_tests PRIVATE support/proj_data_listener.cpp)
if(MOV_PROJ_DB)
    target_compile_definitions(mov_io_station_netcdf_tests PRIVATE MOV_TEST_PROJ_DATA_DIR="${MOV_TEST_PROJ_DATA_DIR}")
endif()

# Writes the canonical files for tools/check_cf.py (not a test).
add_executable(station_nc_fixtures station_nc_fixtures.cpp)
target_link_libraries(station_nc_fixtures PRIVATE mov_station_nc_canonical mov_nc_fixtures mov::options mov::warnings)
mov_enable_static_analysis(station_nc_fixtures)

# The package gate over the station snapshots (decision 44): the ctests
# station_snapshots_not_empty and its _rejects_placeholders twin
# (tests/CMakeLists.txt) run it.
add_executable(check_station_snapshots check_station_snapshots.cpp)
target_link_libraries(check_station_snapshots PRIVATE mov::io mov::options mov::warnings)
mov_enable_static_analysis(check_station_snapshots)

# ---- foreign CF, legacy v4 and hostile station netCDF files ------------------
#
# The fixtures are written at test time with netCDF-C itself (support/nc_build.hpp,
# support/legacy_fixtures.cpp), independent of mov::io.
target_sources(mov_nc_fixtures PRIVATE support/foreign_fixtures.cpp support/legacy_fixtures.cpp)
target_sources(
    mov_io_station_netcdf_tests
    PRIVATE
        test_file_type.cpp
        test_station_netcdf_cocoa.cpp
        test_station_netcdf_foreign.cpp
        test_station_netcdf_foreign_names.cpp
        test_station_netcdf_hostile.cpp
        test_station_netcdf_legacy.cpp
)
# test_file_type.cpp packs its sessions with zlib itself (gzip_test_support.hpp).
find_package(ZLIB REQUIRED)
target_link_libraries(mov_io_station_netcdf_tests PRIVATE ZLIB::ZLIB)
target_sources(mov_io_netcdf_tests PRIVATE test_station_nc_handles.cpp)
target_link_libraries(mov_io_netcdf_tests PRIVATE mov_station_nc_canonical)

# The structure fuzzer (core-design.md 7.5): bytes -> a netCDF schema written
# under the build directory -> every netCDF reader. The ASan allocation cap is
# set by the target itself.
mov_add_fuzz_test(
    fuzz_station_netcdf_structure
    SOURCES fuzz_station_netcdf_structure.cpp
    LIBRARIES mov::io netCDF::netcdf
    CORPUS io/station_netcdf_structure
)
if(TARGET fuzz_station_netcdf_structure)
    target_compile_definitions(
        fuzz_station_netcdf_structure
        PRIVATE MOV_FUZZ_SCRATCH_DIR="${CMAKE_CURRENT_BINARY_DIR}/fuzz_station_netcdf_structure.scratch"
    )
endif()

# Foreign and legacy reader details: time ranking, bounded reads, padding
# options, names, tokens, quality flags, datums, water-level hints, warning
# order.
target_sources(mov_io_station_netcdf_tests PRIVATE test_station_netcdf_foreign_review.cpp)

# The daily file (docs/station-netcdf.md 16, decision 34).
target_sources(mov_io_station_netcdf_tests PRIVATE test_station_netcdf_daily.cpp)
# The writers' stop token (the CLI's interrupt): every series writer.
target_sources(mov_io_station_netcdf_tests PRIVATE test_writer_stop.cpp)

# Parts and their merge (docs/providers-design.md §5.4); bench_part.cpp holds
# a hidden benchmark ("[benchmark]"). Stations' series into one table
# (assemble, in_system: mov/io/series_table.hpp).
mov_add_test(mov_io_part_tests SOURCES test_part.cpp bench_part.cpp test_series_table.cpp LIBRARIES mov::io)

# ---- the sessions of v4 (docs/legacy-formats.md section 10) ------------------
#
# v4's own two files and those of tools/make_legacy_sessions.py
# (tests/fixtures/io/session/), and sessions written at test time
# (support/legacy_session_fixtures.cpp).
target_sources(mov_nc_fixtures PRIVATE support/legacy_session_fixtures.cpp)
# It attaches an HDF5 dimension scale itself.
if(TARGET hdf5::hdf5_hl-shared)
    target_link_libraries(mov_nc_fixtures PRIVATE hdf5::hdf5_hl-shared)
else()
    target_link_libraries(mov_nc_fixtures PRIVATE hdf5::hdf5_hl-static)
endif()
mov_add_test(
    mov_io_legacy_session_tests
    SOURCES test_legacy_path.cpp test_legacy_session.cpp test_legacy_session_hostile.cpp
    LIBRARIES mov::io mov_nc_fixtures
)
target_sources(mov_io_netcdf_tests PRIVATE test_legacy_session_handles.cpp)

mov_add_fuzz_test(fuzz_legacy_path SOURCES fuzz_legacy_path.cpp LIBRARIES mov::io CORPUS io/legacy_path)
# Bytes -> a session file, v4's or a damaged one -> the reader.
mov_add_fuzz_test(
    fuzz_legacy_session
    SOURCES fuzz_legacy_session.cpp
    LIBRARIES mov::io netCDF::netcdf
    CORPUS io/legacy_session
)
if(TARGET fuzz_legacy_session)
    target_compile_definitions(
        fuzz_legacy_session
        PRIVATE MOV_FUZZ_SCRATCH_DIR="${CMAKE_CURRENT_BINARY_DIR}/fuzz_legacy_session.scratch"
    )
endif()

# ---- wire formats (docs/providers-design.md section 4) -----------------------
#
# Request targets, the body checks and the provider response parsers, against
# the recorded responses in tests/fixtures/io/coops/ (provenance.txt there).
mov_add_test(
    mov_io_wire_tests
    SOURCES
        test_wire_body.cpp
        test_json_parse.cpp
        test_coops_targets.cpp
        test_coops_classify.cpp
        test_coops_data.cpp
        test_coops_metadata.cpp
        measure_coops_json.cpp
    CONSTEXPR_SOURCES test_wire_constexpr.cpp
    LIBRARIES mov::io
)
# The depth fuzzer compares against nlohmann's own SAX parser (tests may
# include it; src may not, outside src/io/json/).
find_package(nlohmann_json CONFIG REQUIRED)
mov_add_fuzz_test(
    fuzz_json_depth
    SOURCES fuzz_json_depth.cpp
    LIBRARIES mov::io nlohmann_json::nlohmann_json
    CORPUS io/json_depth
)
# A month of 6-minute records is about 600 KB: the inputs reach 1 MiB, so the
# large-body seeds (a few hundred KB) are mutated whole.
mov_add_fuzz_test(fuzz_coops_json SOURCES fuzz_coops_json.cpp LIBRARIES mov::io CORPUS io/coops_json MAX_LEN 1048576)
mov_add_fuzz_test(
    fuzz_coops_metadata
    SOURCES fuzz_coops_metadata.cpp
    LIBRARIES mov::io
    CORPUS io/coops_metadata
    MAX_LEN 1048576
)

# ---- USGS Water Data (docs/providers-design.md sections 4.9 and 10) ---------
#
# Targets, next links, unit spellings, parse_rfc3339 and the page readers,
# against the recorded responses in tests/fixtures/io/usgs/ (provenance.txt).
mov_add_test(
    mov_io_usgs_tests
    SOURCES test_usgs_targets.cpp test_usgs_classify.cpp test_usgs_items.cpp test_usgs_series.cpp
    CONSTEXPR_SOURCES test_usgs_constexpr.cpp
    LIBRARIES mov::io
)
# A full page of 50,000 values is about 14 MB; the large seeds hold about
# 3,000 (800 KB), so the inputs reach 1 MiB.
mov_add_fuzz_test(fuzz_usgs_items SOURCES fuzz_usgs_items.cpp LIBRARIES mov::io CORPUS io/usgs_items MAX_LEN 1048576)
mov_add_fuzz_test(
    fuzz_usgs_catalog
    SOURCES fuzz_usgs_catalog.cpp
    LIBRARIES mov::io
    CORPUS io/usgs_catalog
    MAX_LEN 1048576
)

# ---- NDBC and gzip (docs/providers-design.md sections 4.2, 4.4, 4.5) ---------
#
# The recorded files in tests/fixtures/io/ndbc/ (provenance.txt there). The
# tests and fuzz targets make gzip bodies with zlib itself
# (gzip_test_support.hpp).
mov_add_test(
    mov_io_ndbc_tests
    SOURCES test_gzip.cpp test_ndbc_targets.cpp test_ndbc_stdmet.cpp test_ndbc_stations.cpp
    LIBRARIES mov::io ZLIB::ZLIB
)
mov_add_fuzz_test(fuzz_gunzip SOURCES fuzz_gunzip.cpp LIBRARIES mov::io ZLIB::ZLIB CORPUS io/gunzip)
mov_add_fuzz_test(fuzz_ndbc_stdmet SOURCES fuzz_ndbc_stdmet.cpp LIBRARIES mov::io CORPUS io/ndbc_stdmet MAX_LEN 262144)
mov_add_fuzz_test(
    fuzz_ndbc_active_stations
    SOURCES fuzz_ndbc_active_stations.cpp
    LIBRARIES mov::io
    CORPUS io/ndbc_active_stations
    MAX_LEN 65536
)
# The scanner against a real XML reader, over the fuzz seeds and mutants
# (label qt).
if(MOV_ENABLE_QT)
    mov_add_test(
        mov_io_ndbc_xml_reference_tests
        QT
        SOURCES qt_main.cpp test_ndbc_xml_reference.cpp
        LIBRARIES mov::io Qt6::Core
    )
endif()
# Live probes of the NDBC file rules (label live; skipped unless
# MOV_LIVE_API=1): the id case per directory and the month codes (L16).
if(MOV_ENABLE_QT)
    mov_add_test(
        mov_io_ndbc_live_tests
        LIVE
        QT
        SOURCES qt_main.cpp test_ndbc_live.cpp
        LIBRARIES mov::io Qt6::Network Qt6::Core
    )
endif()

# ---- the station catalog (docs/station-catalog.md) ----------------------------
#
# The model and its load and refresh rules, the reader and writer against the
# golden files in tests/fixtures/io/station_catalog/ (cases.txt there lists
# each file's verdict), the CO-OPS merge of the recorded station lists, and
# the JSON text helpers.
mov_add_test(
    mov_io_catalog_tests
    SOURCES
        test_station_catalog.cpp
        test_station_catalog_format.cpp
        test_station_catalog_schema.cpp
        test_station_snapshot.cpp
        test_coops_catalog.cpp
        test_json_write.cpp
    LIBRARIES mov::io nlohmann_json::nlohmann_json ZLIB::ZLIB
)
# GeoJSON for the map's station sources (docs/gui-design.md section 5.2):
# the golden file in tests/fixtures/io/geojson/, parsed back with nlohmann.
mov_add_test(
    mov_io_geojson_tests
    SOURCES test_geojson.cpp
    CONSTEXPR_SOURCES test_geojson_constexpr.cpp
    LIBRARIES mov::io nlohmann_json::nlohmann_json
)
# The series JSON (docs/series-json.md), golden files in
# tests/fixtures/io/series_json/.
mov_add_test(mov_io_series_json_tests SOURCES test_series_json.cpp LIBRARIES mov::io)
target_compile_definitions(mov_io_catalog_tests PRIVATE MOV_TEST_REPO_DIR="${PROJECT_SOURCE_DIR}")
# Inputs up to 1 MiB, so the size limits and the unknown-member bound are
# reached.
mov_add_fuzz_test(
    fuzz_station_catalog
    SOURCES fuzz_station_catalog.cpp
    LIBRARIES mov::io
    CORPUS io/station_catalog
    MAX_LEN 1048576
)

# The JSON Schema half of the station catalog and the series JSON
# (tools/check_json_schemas.py: the schemas, the fixtures' schema verdicts,
# the specs' worked examples). It needs the jsonschema package (pinned in the
# dev image and the format-compliance job) and skips without it.
find_package(Python3 3.11 COMPONENTS Interpreter QUIET)
if(Python3_Interpreter_FOUND)
    add_test(NAME json_schemas COMMAND ${Python3_EXECUTABLE} -I "${PROJECT_SOURCE_DIR}/tools/check_json_schemas.py")
    set_tests_properties(json_schemas PROPERTIES SKIP_RETURN_CODE 77)
endif()

# ---- GitHub (docs/providers-design.md section 6.8) ---------------------------
#
# The update check's latest-release body (tests/fixtures/io/github/).
mov_add_test(mov_io_github_tests SOURCES test_github.cpp LIBRARIES mov::io)
mov_add_fuzz_test(
    fuzz_github_release
    SOURCES fuzz_github_release.cpp
    LIBRARIES mov::io
    CORPUS io/github_release
    MAX_LEN 65536
)
