# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 Zach Cobell

# metocean-data (docs/cli.md): the command line parser, the outcome and its
# exit codes, the rendering of errors and warnings, and the commands run
# in-process; then the binary itself, end to end.

find_package(nlohmann_json CONFIG REQUIRED)

mov_add_test(
    mov_cli_tests
    SOURCES
        test_to_command.cpp
        test_describe.cpp
        test_convert.cpp
        test_gauges.cpp
        test_built_gauges.cpp
        test_hwm_stats.cpp
        test_terminal.cpp
        test_network_args.cpp
        test_network_pure.cpp
        test_units.cpp
    CONSTEXPR_SOURCES test_outcome_constexpr.cpp
    LIBRARIES mov::cli mov_nc_fixtures mov_station_nc_canonical nlohmann_json::nlohmann_json
)
# The station and model readers look EPSG codes up: point mov::io at this
# build's proj.db before the run (as tests/io does).
target_sources(mov_cli_tests PRIVATE "${PROJECT_SOURCE_DIR}/tests/io/support/proj_data_listener.cpp")
if(MOV_PROJ_DB)
    get_filename_component(mov_cli_proj_data_dir "${MOV_PROJ_DB}" DIRECTORY)
    target_compile_definitions(mov_cli_tests PRIVATE MOV_TEST_PROJ_DATA_DIR="${mov_cli_proj_data_dir}")
endif()

mov_add_fuzz_test(fuzz_to_command SOURCES fuzz_to_command.cpp LIBRARIES mov::cli CORPUS cli/to_command)

# ---- the binary, end to end -------------------------------------------------
#
# mov_add_cli_test(<name> CODE <exit code> ARGS ... [STDOUT_FILE <golden>]
#                  [STDOUT_REGEX <regex>] [STDERR_REGEX <regex>] [STDERR_EMPTY]
#                  [OUTPUT_FILE <path> EXPECT_OUTPUT_FILE <golden>]
#                  [PACKAGED_PROJ_DATA | RELOCATED_EMPTY_PROJ_DB])
# runs metocean-data through run_cli.cmake. Goldens live in
# tests/fixtures/cli/. A test points PROJ at the vcpkg proj.db through
# MOV_PROJ_DATA, unless PACKAGED_PROJ_DATA: then the binary finds the proj.db
# staged beside it, as in a package (src/cli/main.cpp), with MOV_PROJ_DATA
# cleared, or with RELOCATED_EMPTY_PROJ_DB (which implies it) an empty one
# beside a link to it (run_cli.cmake).
set(cli_fixtures "${PROJECT_SOURCE_DIR}/tests/fixtures")
function(mov_add_cli_test name)
    cmake_parse_arguments(
        PARSE_ARGV 1
        arg
        "STDERR_EMPTY;PACKAGED_PROJ_DATA;RELOCATED_EMPTY_PROJ_DB"
        "CODE;STDOUT_FILE;STDOUT_REGEX;STDERR_REGEX;OUTPUT_FILE;EXPECT_OUTPUT_FILE"
        "ARGS"
    )
    list(JOIN arg_ARGS "|" joined)
    set(defines "-DCLI=$<TARGET_FILE:metocean-data>" "-DARGS=${joined}" "-DEXPECT_CODE=${arg_CODE}")
    # A cross build (dev-msvc-xwin) runs the binary through its emulator (Wine).
    if(CMAKE_CROSSCOMPILING_EMULATOR)
        list(JOIN CMAKE_CROSSCOMPILING_EMULATOR "|" emulator)
        list(APPEND defines "-DEMULATOR=${emulator}")
    endif()
    foreach(
        key
        STDOUT_FILE
        STDOUT_REGEX
        STDERR_REGEX
        OUTPUT_FILE
        EXPECT_OUTPUT_FILE
    )
        if(DEFINED arg_${key})
            if(key STREQUAL "STDOUT_FILE")
                list(APPEND defines "-DEXPECT_STDOUT_FILE=${arg_${key}}")
            elseif(key STREQUAL "STDOUT_REGEX" OR key STREQUAL "STDERR_REGEX")
                list(APPEND defines "-DEXPECT_${key}=${arg_${key}}")
            else()
                list(APPEND defines "-D${key}=${arg_${key}}")
            endif()
        endif()
    endforeach()
    if(arg_STDERR_EMPTY)
        list(APPEND defines "-DEXPECT_STDERR_EMPTY=ON")
    endif()
    if(arg_RELOCATED_EMPTY_PROJ_DB)
        set(arg_PACKAGED_PROJ_DATA ON)
        list(
            APPEND defines
            "-DRELOCATE_DIR=${CMAKE_CURRENT_BINARY_DIR}/cli_${name}/bin"
            "-DPROJ_DATA_DIR=${MOV_APP_PROJ_DATA_DIR}"
        )
    endif()
    add_test(NAME cli_${name} COMMAND ${CMAKE_COMMAND} ${defines} -P "${CMAKE_CURRENT_SOURCE_DIR}/run_cli.cmake")
    set_tests_properties(cli_${name} PROPERTIES LABELS cli TIMEOUT 60)
    if(arg_PACKAGED_PROJ_DATA)
        # Not even the caller's: it would override the staged file.
        set_property(TEST cli_${name} APPEND PROPERTY ENVIRONMENT_MODIFICATION "MOV_PROJ_DATA=unset:")
    elseif(MOV_PROJ_DB)
        get_filename_component(proj_dir "${MOV_PROJ_DB}" DIRECTORY)
        set_property(TEST cli_${name} APPEND PROPERTY ENVIRONMENT "MOV_PROJ_DATA=${proj_dir}")
    endif()
endfunction()

mov_add_cli_test(no_command CODE 2 STDERR_REGEX "^metocean-data: error: no command given")
mov_add_cli_test(unknown_command CODE 2 ARGS tides STDERR_REGEX "unknown command 'tides'")
string(REGEX REPLACE "([.+])" "\\\\\\1" version_regex "${MOV_VERSION}")
mov_add_cli_test(version CODE 0 ARGS --version STDOUT_REGEX "^metocean-data ${version_regex}\n$" STDERR_EMPTY)
mov_add_cli_test(help CODE 0 ARGS --help STDOUT_REGEX "^Usage: metocean-data" STDERR_EMPTY)
mov_add_cli_test(
    hwm_stats_text
    CODE 0
    ARGS hwm-stats "${cli_fixtures}/core/hwm/hwm_basic.csv" --units m
    STDOUT_FILE "${cli_fixtures}/cli/hwm_basic_m.txt"
    STDERR_EMPTY
)
mov_add_cli_test(
    hwm_stats_json_feet
    CODE 0
    ARGS hwm-stats "${cli_fixtures}/core/hwm/hwm_ft.csv" --units ft --format json
    STDOUT_FILE "${cli_fixtures}/cli/hwm_ft_origin.json"
    STDERR_EMPTY
)
mov_add_cli_test(
    hwm_stats_all_dry
    CODE 3
    ARGS hwm-stats "${cli_fixtures}/core/hwm/hwm_allDry.csv" --units m
    STDERR_REGEX "all 3 marks are dry"
)
mov_add_cli_test(
    hwm_stats_v4_option
    CODE 2
    ARGS hwm-stats -f "${cli_fixtures}/core/hwm/hwm_allDry.csv" -z
    STDERR_REGEX "'-f' is a v4 option"
)
mov_add_cli_test(
    convert_imeds_csv_stdout
    CODE 0
    ARGS convert "${cli_fixtures}/io/imeds/mllw_small.imeds" -o - --format csv
    STDOUT_FILE "${cli_fixtures}/cli/mllw_small.csv"
    STDERR_EMPTY
)
mov_add_cli_test(
    convert_imeds_to_imeds_file
    CODE 0
    ARGS convert "${cli_fixtures}/io/imeds/mllw_small.imeds" -o "${CMAKE_CURRENT_BINARY_DIR}/cli_round_trip.imeds"
    OUTPUT_FILE "${CMAKE_CURRENT_BINARY_DIR}/cli_round_trip.imeds"
    EXPECT_OUTPUT_FILE "${cli_fixtures}/cli/mllw_small.imeds"
    STDERR_EMPTY
)
mov_add_cli_test(
    convert_adcirc_ascii_json
    CODE 0
    ARGS
        convert
        "${cli_fixtures}/io/adcirc/legacy/fort.61"
        -o
        -
        --format
        json
        --crs
        EPSG:4326
        --station-file
        "${cli_fixtures}/io/adcirc/legacy/stations.csv"
        --kind
        elevation
        --cold-start
        2010-01-01T00:00:00Z
        --stations
        0,2
    STDOUT_FILE "${cli_fixtures}/cli/fort61_stations_0_2.json"
    STDERR_EMPTY
)
mov_add_cli_test(
    convert_option_not_for_input
    CODE 2
    ARGS convert "${cli_fixtures}/io/imeds/mllw_small.imeds" -o - --format csv --crs EPSG:4326
    STDERR_REGEX "--crs does not apply: the input is IMEDS"
)
mov_add_cli_test(
    convert_missing_input
    CODE 1
    ARGS convert "${CMAKE_CURRENT_BINARY_DIR}/no_such_input.imeds" -o - --format csv
    STDERR_REGEX "^metocean-data: error: cannot open '"
)
mov_add_cli_test(
    convert_diagnostics_json
    CODE 0
    ARGS convert "${cli_fixtures}/io/imeds/unsorted.imeds" -o - --format csv --diagnostics json
    STDERR_REGEX "^\\{\"severity\":\"warning\",\"code\":\"warning\\.times_reordered\""
)

# The network commands: the dry run of the Qt build sends nothing; a build
# without the Qt layers refuses them.
if(MOV_ENABLE_QT)
    mov_add_cli_test(
        fetch_dry_run
        CODE 0
        ARGS
            fetch
            coops
            --station
            8729840
            --product
            water_level
            --datum
            MSL
            --start
            2026-10-01T00:00:00Z
            --end
            2026-10-01T01:00:00Z
            --catalog
            "${cli_fixtures}/io/station_catalog/coops_lists.json"
            --dry-run
        STDOUT_REGEX "8729840 https://api\\.tidesandcurrents\\.noaa\\.gov/api/prod/datagetter\\?product=water_level"
        STDERR_EMPTY
    )
    # stations list over the CO-OPS golden catalog, in each format: every
    # type (prediction-only stations included; the JSON is the catalog
    # itself), one type, and several, by token and by name (decisions 70,
    # 116). Goldens in tests/fixtures/cli/stations/.
    set(coops_golden "${cli_fixtures}/io/station_catalog/coops_lists.json")
    foreach(format text csv json)
        if(format STREQUAL "json")
            set(all_golden "${coops_golden}")
        else()
            set(all_golden "${cli_fixtures}/cli/stations/coops_all.${format}")
        endif()
        mov_add_cli_test(
            stations_list_all_${format}
            CODE 0
            ARGS stations list --provider coops --catalog "${coops_golden}" --format ${format}
            STDOUT_FILE "${all_golden}"
            STDERR_EMPTY
        )
        mov_add_cli_test(
            stations_list_predictions_${format}
            CODE 0
            ARGS stations list --provider coops --catalog "${coops_golden}" --type predictions --format ${format}
            STDOUT_FILE "${cli_fixtures}/cli/stations/coops_predictions.${format}"
            STDERR_EMPTY
        )
        mov_add_cli_test(
            stations_list_air_gap_met_${format}
            CODE 0
            ARGS
                stations
                list
                --provider
                coops
                --catalog
                "${coops_golden}"
                --type
                noaa_coops.air_gap,met
                --format
                ${format}
            STDOUT_FILE "${cli_fixtures}/cli/stations/coops_air_gap_met.${format}"
            STDERR_EMPTY
        )
    endforeach()
    mov_add_cli_test(
        stations_list_unknown_type
        CODE 2
        ARGS stations list --provider coops --type tides
        STDERR_REGEX
            "invalid value 'tides' for --type: coops types, separated by commas: water_level, met, air_gap, predictions"
    )
    mov_add_cli_test(
        stations_list_other_provider_type
        CODE 2
        ARGS stations list --provider coops --type water_level,ndbc.buoy
        STDERR_REGEX
            "invalid value 'ndbc\\.buoy' for --type: an ndbc type; coops types: water_level, met, air_gap, predictions"
    )
    # The proj.db a package ships beside the program (decision 48): found
    # without MOV_PROJ_DATA, and used exactly, so an empty one is an error
    # even where PROJ has a copy built in (Linux, macOS). WGS 84 / UTM 15N:
    # (500000 m, 3320000 m) is 93 W (or a hair east of it), 30.01 N.
    set(utm_args
        convert
        "${cli_fixtures}/cli/utm15n/fort.61"
        --station-file
        "${cli_fixtures}/cli/utm15n/stations.csv"
        --kind
        elevation
        --crs
        EPSG:32615
        --cold-start
        2010-01-01T00:00:00Z
        -o
        -
        --format
        json
    )
    mov_add_cli_test(
        convert_packaged_proj_db
        CODE 0
        ARGS ${utm_args}
        STDOUT_REGEX "\"lon\":-9[23](\\.[0-9]+)?,\"lat\":30\\.01"
        STDERR_EMPTY
        PACKAGED_PROJ_DATA
    )
    # A hard link to the binary in another directory; on Windows it would
    # also need its DLLs there.
    if(NOT WIN32)
        mov_add_cli_test(
            convert_packaged_proj_db_broken
            CODE 1
            ARGS ${utm_args}
            STDERR_REGEX "the projection database is not available"
            RELOCATED_EMPTY_PROJ_DB
        )
    endif()
else()
    mov_add_cli_test(
        fetch_needs_network
        CODE 2
        ARGS fetch ndbc --station 41002 --start 2026-10-01T00:00:00Z --end 2026-10-02T00:00:00Z -o x.csv
        STDERR_REGEX "'fetch' needs the network"
    )
endif()

# A reader that leaves early: no SIGPIPE death, no error, the run's own code.
# Each test makes its own large input.
if(WIN32)
    # ERROR_NO_DATA from _write, mapped to EPIPE (terminal.cpp).
    add_executable(cli_windows_pipe_reader windows_pipe_reader.cpp)
    target_link_libraries(cli_windows_pipe_reader PRIVATE mov::options mov::warnings)
    add_test(
        NAME cli_broken_pipe
        COMMAND cli_windows_pipe_reader "$<TARGET_FILE:metocean-data>" "${CMAKE_CURRENT_BINARY_DIR}/cli_broken_pipe"
    )
else()
    add_test(
        NAME cli_broken_pipe
        COMMAND
            sh "${CMAKE_CURRENT_SOURCE_DIR}/epipe.sh" "$<TARGET_FILE:metocean-data>"
            "${CMAKE_CURRENT_BINARY_DIR}/cli_broken_pipe"
    )
endif()
set_tests_properties(cli_broken_pipe PROPERTIES LABELS cli TIMEOUT 60)

# A path that is not ASCII, end to end: argv and the file name as UTF-8 (on
# Windows through the manifest's UTF-8 code page, which the clang-cl
# cross-check does not embed, so it is not registered there).
if(NOT (MSVC AND CMAKE_CXX_COMPILER_ID STREQUAL "Clang"))
    set(cli_non_ascii_input "${CMAKE_CURRENT_BINARY_DIR}/café/café.imeds")
    file(MAKE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/café")
    file(COPY_FILE "${cli_fixtures}/io/imeds/mllw_small.imeds" "${cli_non_ascii_input}")
    mov_add_cli_test(
        convert_non_ascii_path
        CODE 0
        ARGS convert "${cli_non_ascii_input}" -o - --format csv
        STDOUT_FILE "${cli_fixtures}/cli/mllw_small.csv"
        STDERR_EMPTY
    )
endif()

# ---- the network commands (Qt) ----------------------------------------------
#
# fetch and stations in-process, over the providers' FakeTransport and
# cassettes (mov::test_providers, tests/support/providers): no test here
# reaches the internet.
if(MOV_ENABLE_QT)
    find_package(Qt6 REQUIRED COMPONENTS Core Network)
    mov_add_test(
        mov_cli_qt_tests
        QT
        SOURCES qt/main.cpp qt/test_network_commands.cpp
        LIBRARIES mov::cli_qt mov::test_providers Qt6::Core Qt6::Network
    )
    # A hidden case ("[.rss]", run alone): the peak memory of a large fetch
    # (getrusage, POSIX). A measurement, not a contract: it asserts no bound.
    if(NOT WIN32)
        target_sources(mov_cli_qt_tests PRIVATE qt/bench_rss.cpp)
    endif()
endif()
