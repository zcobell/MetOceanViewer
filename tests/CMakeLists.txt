# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 Zach Cobell

find_package(Catch2 3 CONFIG REQUIRED)
include(Catch)

add_subdirectory(support)

# mov_add_test(<name> [SOURCES ...] [CONSTEXPR_SOURCES ...] LIBRARIES ...)
#
# One Catch2 executable per module (tests/core -> mov_core_tests, ...); each
# TEST_CASE becomes its own ctest test. Every executable links
# mov::test_support, whose mov::test::fixture() resolves files under
# tests/fixtures/.
#
# CONSTEXPR_SOURCES hold STATIC_REQUIRE tests. They build twice:
#   <name>_constexpr          STATIC_REQUIRE is a static_assert: a false
#                             check fails the build
#   <name>_relaxed_constexpr  CATCH_CONFIG_RUNTIME_STATIC_REQUIRE: the same
#                             checks at run time, for a debugger and coverage
#
# mov_add_test(<name> QT|GUI SOURCES ... LIBRARIES ...)
#
# A Qt test executable. Its sources supply main() (one QCoreApplication or
# QGuiApplication per process, created before Catch2 runs), so it is one
# ctest test.
#   QT   label `qt`: QT_QPA_PLATFORM=offscreen, no display or GL needed; runs
#        on every CI platform.
#   GUI  label `gui`: renders, so it needs a display and OpenGL
#        (mov_add_gui_run). Jobs without a display exclude the label.
#   PARTS <tag>...  runs the executable as several ctest tests instead
#        of one: <name>_<tag> has the cases with that Catch2 tag and none of
#        the tags before it, <name>_rest those with none of them. So every
#        case that is not hidden runs exactly once, in its part's random
#        order. Not Catch2's --shard-index: it cuts the shuffled list, so
#        shards of different seeds repeat cases and leave others out.
# On Windows, Qt's bin directory goes on the test's PATH.
#
# mov_add_test(<name> LIVE [QT] SOURCES ... LIBRARIES ...)
#
# A test of the real provider APIs (docs/providers-design.md §10.5): one
# ctest test labelled `live` (with QT, a Qt executable as above, offscreen).
# Every test preset excludes the label, and a preset's filter also applies
# to -L, so the live tests run by build directory:
#   MOV_LIVE_API=1 ctest --test-dir build/<preset> -L live
# Each test case starts with mov::test::require_live_api()
# (mov/test/live.hpp), so without the opt-in it skips and ctest reports the
# skip (Catch2's exit code 4); tests/live adds the label's guard test, which
# fails without the opt-in.
function(mov_add_test name)
    cmake_parse_arguments(PARSE_ARGV 1 arg "QT;GUI;LIVE" "" "SOURCES;CONSTEXPR_SOURCES;LIBRARIES;PARTS")
    if(arg_PARTS AND (arg_LIVE OR NOT (arg_QT OR arg_GUI)))
        message(FATAL_ERROR "mov_add_test(${name}): PARTS needs QT or GUI")
    endif()
    if(arg_LIVE)
        if(arg_GUI OR arg_CONSTEXPR_SOURCES)
            message(FATAL_ERROR "mov_add_test(${name}): LIVE combines with QT only")
        endif()
        if(arg_QT)
            _mov_test_executable(${name} NO_TEST SOURCES ${arg_SOURCES} LIBRARIES ${arg_LIBRARIES})
            _mov_add_qt_parts(live ${name})
        else()
            _mov_test_executable(${name} CATCH_MAIN SOURCES ${arg_SOURCES} LIBRARIES ${arg_LIBRARIES})
            set_tests_properties(${name} PROPERTIES LABELS live)
        endif()
        set_tests_properties(${name} PROPERTIES SKIP_RETURN_CODE 4 TIMEOUT 300)
        add_dependencies(live_api_tests ${name})
        return()
    endif()
    if(arg_QT OR arg_GUI)
        if(arg_QT AND arg_GUI)
            message(FATAL_ERROR "mov_add_test(${name}): QT and GUI are exclusive")
        endif()
        if(arg_CONSTEXPR_SOURCES)
            message(FATAL_ERROR "mov_add_test(${name}): CONSTEXPR_SOURCES do not combine with QT or GUI")
        endif()
        _mov_test_executable(${name} NO_TEST SOURCES ${arg_SOURCES} LIBRARIES ${arg_LIBRARIES})
        if(arg_GUI)
            _mov_add_qt_parts(gui ${name} ${arg_PARTS})
        else()
            _mov_add_qt_parts(qt ${name} ${arg_PARTS})
        endif()
        return()
    endif()
    if(arg_SOURCES)
        _mov_test_executable(${name} CATCH_MAIN DISCOVER SOURCES ${arg_SOURCES} LIBRARIES ${arg_LIBRARIES})
    endif()
    if(arg_CONSTEXPR_SOURCES)
        foreach(variant IN ITEMS constexpr relaxed_constexpr)
            _mov_test_executable(
                ${name}_${variant}
                CATCH_MAIN
                DISCOVER
                SOURCES ${arg_CONSTEXPR_SOURCES}
                LIBRARIES ${arg_LIBRARIES}
            )
        endforeach()
        target_compile_definitions(${name}_relaxed_constexpr PRIVATE CATCH_CONFIG_RUNTIME_STATIC_REQUIRE)
    endif()
endfunction()

# _mov_test_executable(<name> [CATCH_MAIN] [DISCOVER|NO_TEST] SOURCES ... LIBRARIES ...)
#
# What every test executable shares: the link line, the test-only warning
# exceptions, static analysis, the coverage target's dependency list and
# NoAssertions (a test case that checks nothing fails). CATCH_MAIN links
# Catch2's main (the Qt tests bring their own). DISCOVER registers each
# TEST_CASE as its own ctest test, NO_TEST none (the caller adds them);
# otherwise the executable is one ctest test.
function(_mov_test_executable name)
    cmake_parse_arguments(PARSE_ARGV 1 arg "CATCH_MAIN;DISCOVER;NO_TEST" "" "SOURCES;LIBRARIES")
    add_executable(${name} ${arg_SOURCES})
    if(arg_CATCH_MAIN)
        set(catch Catch2::Catch2WithMain)
    else()
        set(catch Catch2::Catch2)
    endif()
    target_link_libraries(
        ${name}
        PRIVATE ${arg_LIBRARIES} mov::test_support ${catch} mov::options mov::warnings
    )
    # Catch2's SKIP and FAIL throw, so MSVC reports the rest of a test that
    # skips on a platform (`if constexpr (not available) { SKIP(...); }`) as
    # unreachable code (C4702). Tests only; src keeps the warning.
    if(MSVC)
        target_compile_options(${name} PRIVATE /wd4702)
    endif()
    # GCC 14's flow analysis in optimized builds (Release, RelWithDebInfo:
    # the package presets) reports variant and optional storage that
    # Catch2's expression templates inline (fetch::Error, optional<seconds>)
    # as maybe uninitialized, and at -O3 (Release) also as null after a REQUIRE
    # of it. These stay warnings, shown in the log, but do not fail a test
    # build; src keeps them as errors, and Debug builds of tests too.
    if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
        target_compile_options(
            ${name}
            PRIVATE
                $<$<NOT:$<CONFIG:Debug>>:-Wno-error=maybe-uninitialized>
                $<$<CONFIG:Release>:-Wno-error=null-dereference>
        )
    endif()
    # The application's UTF-8 code page and long-path settings, so tests of
    # paths and of the app's self-test see what the app sees. MSVC's linker
    # merges the manifest; the clang-cl cross-check (lld-link) is left out.
    if(MSVC AND NOT CMAKE_CXX_COMPILER_ID STREQUAL "Clang")
        target_sources(${name} PRIVATE "${PROJECT_SOURCE_DIR}/tests/support/windows/test.manifest")
    endif()
    mov_enable_static_analysis(${name})
    set_property(GLOBAL APPEND PROPERTY MOV_TEST_TARGETS ${name})
    if(arg_DISCOVER)
        # An instrumented build takes longer, up to eight times.
        set(case_timeout 60)
        if(MOV_ENABLE_COVERAGE OR MOV_ENABLE_SANITIZER_ADDRESS)
            set(case_timeout 240)
        endif()
        # PRE_TEST: list tests when ctest runs, not at build time, so
        # discovery sees the same runtime environment (DLL paths, sanitizer
        # options).
        catch_discover_tests(
            ${name}
            DISCOVERY_MODE PRE_TEST
            TEST_PREFIX "${name}:"
            EXTRA_ARGS --warn NoAssertions
            PROPERTIES TIMEOUT ${case_timeout}
        )
    elseif(NOT arg_NO_TEST)
        add_test(NAME ${name} COMMAND ${name} --warn NoAssertions)
    endif()
endfunction()

# mov_add_gui_run(<test> COMMAND <command>...)
#
# Adds the ctest test <test>, which renders (label gui). On Linux it runs under
# xvfb-run when that is found (Mesa provides GL in software), on a server of
# its own with a 24-bit screen (the default is 8-bit; GL wants 24). Such tests
# run side by side; each counts as two processors, as Mesa draws on threads of
# its own. Each looks for a free server from another number, since two that
# start at once can both take the same one for free.
# Without xvfb-run the tests share the desktop, where the window of one takes
# the keyboard focus from another's: RESOURCE_LOCK display has them take turns.
function(mov_add_gui_run test)
    cmake_parse_arguments(PARSE_ARGV 1 arg "" "" "COMMAND")
    set(launcher "")
    if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
        find_program(MOV_XVFB_RUN xvfb-run)
        if(MOV_XVFB_RUN)
            get_property(server GLOBAL PROPERTY MOV_NEXT_XVFB_SERVER)
            if(NOT server)
                set(server 100)
            endif()
            math(EXPR next "${server} + 10")
            set_property(GLOBAL PROPERTY MOV_NEXT_XVFB_SERVER ${next})
            # --auto-servernum starts at the number given before it.
            set(launcher
                sh
                "${PROJECT_SOURCE_DIR}/tests/xvfb_run.sh"
                "${MOV_XVFB_RUN}"
                --server-num=${server}
                --auto-servernum
                "--server-args=-screen 0 1600x1000x24"
                --
            )
        endif()
    endif()
    add_test(NAME ${test} COMMAND ${launcher} ${arg_COMMAND})
    set_tests_properties(${test} PROPERTIES LABELS gui TIMEOUT 120)
    if(NOT WIN32)
        # Before it is killed, one that hangs says in which case: Catch2 does on
        # either signal, and ASan where, on the SIGABRT of xvfb_run.sh.
        set_tests_properties(${test} PROPERTIES TIMEOUT_SIGNAL_NAME SIGTERM TIMEOUT_SIGNAL_GRACE_PERIOD 30)
    endif()
    if(launcher)
        set_tests_properties(${test} PROPERTIES PROCESSORS 2)
    else()
        set_tests_properties(${test} PROPERTIES RESOURCE_LOCK display)
    endif()
    if(WIN32)
        set_property(
            TEST ${test}
            APPEND
            PROPERTY ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:Qt6::Core>"
        )
    endif()
endfunction()

# _mov_add_qt_run(<label> <test> <executable> [<filter>])
#
# One ctest test of a Qt executable: with the label `gui` on a display
# (mov_add_gui_run), else offscreen.
function(_mov_add_qt_run label test executable)
    set(arguments --warn NoAssertions ${ARGN})
    if(label STREQUAL "gui")
        mov_add_gui_run(${test} COMMAND $<TARGET_FILE:${executable}> ${arguments})
        return()
    endif()
    # The target's name, so that a cross build runs it through its emulator.
    add_test(NAME ${test} COMMAND ${executable} ${arguments})
    set_tests_properties(
        ${test}
        PROPERTIES LABELS ${label} TIMEOUT 120 ENVIRONMENT QT_QPA_PLATFORM=offscreen
    )
    if(WIN32)
        # Qt's warnings go to the debugger otherwise, where a log has none.
        set_property(TEST ${test} APPEND PROPERTY ENVIRONMENT QT_FORCE_STDERR_LOGGING=1)
        set_property(
            TEST ${test}
            APPEND
            PROPERTY ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:Qt6::Core>"
        )
    endif()
endfunction()

# _mov_add_qt_parts(<label> <executable> [<tag>...])
#
# The ctest tests of a Qt executable: one, or its PARTS (mov_add_test). Their
# names are in the executable's property MOV_CTEST_NAMES.
function(_mov_add_qt_parts label name)
    if(NOT ARGN)
        _mov_add_qt_run(${label} ${name} ${name})
        set_property(TARGET ${name} PROPERTY MOV_CTEST_NAMES ${name})
        return()
    endif()
    set(tests "")
    # A tag picks hidden cases too, unless they are left out by name.
    set(others "~[.]")
    foreach(tag IN LISTS ARGN)
        string(MAKE_C_IDENTIFIER "${tag}" part)
        _mov_add_qt_run(${label} ${name}_${part} ${name} "[${tag}]${others}")
        list(APPEND tests ${name}_${part})
        string(APPEND others "~[${tag}]")
    endforeach()
    _mov_add_qt_run(${label} ${name}_rest ${name} "${others}")
    list(APPEND tests ${name}_rest)
    set_property(TARGET ${name} PROPERTY MOV_CTEST_NAMES ${tests})
endfunction()

# Every executable of the `live` label (mov_add_test(... LIVE ...) adds
# itself), so a job that runs only those (.github/workflows/live-api.yml)
# builds only them:
#   cmake --build --preset <p> --target live_api_tests
add_custom_target(live_api_tests)

add_subdirectory(core)
add_subdirectory(io)
add_subdirectory(fetch)
add_subdirectory(view)
add_subdirectory(cli)
add_subdirectory(live)
add_subdirectory(chart_bench)
if(MOV_ENABLE_QT)
    add_subdirectory(providers)
    add_subdirectory(app)
    add_subdirectory(ui)
endif()

# The Qt-free layers (core, io, fetch, view) stay Qt-free at the source level
# too; cmake/Layering.cmake guards the link level.
mov_qt_free_source_dirs(qt_free_dirs)
add_test(
    NAME qt_free_sources
    COMMAND ${CMAKE_COMMAND} "-DMOV_SOURCE_DIRS=${qt_free_dirs}" -P "${PROJECT_SOURCE_DIR}/cmake/CheckQtIncludes.cmake"
)
# app and its tests include only Qt Core and Concurrent by module path. A
# text scan, so it runs in every build, Qt or not.
add_test(
    NAME app_qt_includes
    COMMAND
        ${CMAKE_COMMAND} "-DMOV_SOURCE_DIRS=${PROJECT_SOURCE_DIR}/src/app;${PROJECT_SOURCE_DIR}/tests/app"
        "-DMOV_ALLOWED_QT_MODULES=${MOV_LAYER_app_QT_ALLOWED}" -P "${PROJECT_SOURCE_DIR}/cmake/CheckQtIncludes.cmake"
)

# Names in mov::core::detail are core-private (detail/core_key.hpp): no other
# layer, and no test of another layer, uses them.
add_test(
    NAME core_detail_fence
    COMMAND
        ${CMAKE_COMMAND} "-DMOV_REPO=${PROJECT_SOURCE_DIR}" -P "${PROJECT_SOURCE_DIR}/cmake/CheckCoreDetailFence.cmake"
)
add_test(
    NAME core_detail_fence_rejects_violations
    COMMAND
        ${CMAKE_COMMAND} "-DMOV_REPO=${PROJECT_SOURCE_DIR}" -P
        "${CMAKE_CURRENT_SOURCE_DIR}/cmake/core_detail_fence/run.cmake"
)

# MOV_PRERELEASE in the version and in the packages' metadata.
add_test(
    NAME prerelease_version
    COMMAND
        ${CMAKE_COMMAND} "-DMOV_REPO=${PROJECT_SOURCE_DIR}" "-DWORK_DIR=${CMAKE_CURRENT_BINARY_DIR}/prerelease_version"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/version/run.cmake"
)

# The packages are named by the same version (packaging/, with the Qt layers).
if(MOV_ENABLE_QT)
    add_test(
        NAME package_version
        COMMAND
            ${CMAKE_COMMAND} "-DCPACK_CONFIG=${PROJECT_BINARY_DIR}/CPackConfig.cmake" "-DVERSION=${MOV_VERSION}" -P
            "${CMAKE_CURRENT_SOURCE_DIR}/cmake/version/package.cmake"
    )
endif()

# The Windows installer is the user's alone. CPack writes its
# script on any system; the stand-in for Inno Setup is a shell script.
if(UNIX)
    add_test(
        NAME windows_installer_script
        COMMAND
            ${CMAKE_COMMAND} "-DMOV_REPO=${PROJECT_SOURCE_DIR}"
            "-DWORK_DIR=${CMAKE_CURRENT_BINARY_DIR}/windows_installer" "-DCPACK=${CMAKE_CPACK_COMMAND}" -P
            "${CMAKE_CURRENT_SOURCE_DIR}/cmake/windows_installer/run.cmake"
    )
    set_tests_properties(windows_installer_script PROPERTIES SKIP_REGULAR_EXPRESSION "skipped: this CPack")
endif()

# The guards themselves: each must reject what it exists to reject.
add_test(
    NAME layering_guard_rejects_violations
    COMMAND
        ${CMAKE_COMMAND} "-DMOV_REPO=${PROJECT_SOURCE_DIR}" "-DWORK_DIR=${CMAKE_CURRENT_BINARY_DIR}/layering_guard"
        "-DGENERATOR=${CMAKE_GENERATOR}" "-DCXX_COMPILER=${CMAKE_CXX_COMPILER}" -P
        "${CMAKE_CURRENT_SOURCE_DIR}/cmake/layering/run.cmake"
)
add_test(
    NAME qt_include_scanner_rejects_qt_headers
    COMMAND
        ${CMAKE_COMMAND} "-DMOV_REPO=${PROJECT_SOURCE_DIR}" -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/qt_include/run.cmake"
)
set_tests_properties(layering_guard_rejects_violations qt_include_scanner_rejects_qt_headers PROPERTIES TIMEOUT 300)

# Negative-compile checks of the core's strong types (GCC/Clang flag syntax;
# MSVC's warning flags differ and are not covered yet).
if(NOT MSVC)
    # The harness runs the compiler by hand, so it needs the flags that pick
    # the standard library and SDK (-stdlib=libc++, -isysroot on macOS) too.
    # Cases tagged `requires-diagnostic` are skipped only on Apple Clang when
    # it lacks the diagnostic (see cmake/compile_fail/run.cmake).
    set(compile_fail_flags "${CMAKE_CXX_FLAGS}")
    if(CMAKE_OSX_SYSROOT)
        string(APPEND compile_fail_flags " -isysroot ${CMAKE_OSX_SYSROOT}")
    endif()
    add_test(
        NAME core_compile_fail_checks
        COMMAND
            ${CMAKE_COMMAND} "-DCXX_COMPILER=${CMAKE_CXX_COMPILER}" "-DCXX_COMPILER_ID=${CMAKE_CXX_COMPILER_ID}"
            "-DCXX_FLAGS=${compile_fail_flags}" "-DWORK_DIR=${CMAKE_CURRENT_BINARY_DIR}/compile_fail_probe"
            "-DINCLUDE_DIR=${PROJECT_SOURCE_DIR}/src/core/include"
            "-DSOURCE_DIR=${CMAKE_CURRENT_SOURCE_DIR}/cmake/compile_fail" -P
            "${CMAKE_CURRENT_SOURCE_DIR}/cmake/compile_fail/run.cmake"
    )
    set_tests_properties(core_compile_fail_checks PROPERTIES TIMEOUT 300)
    # The same for io's netCDF names (compile-time checked literals, no view
    # of a temporary). Those headers need only the standard library.
    add_test(
        NAME io_compile_fail_checks
        COMMAND
            ${CMAKE_COMMAND} "-DCXX_COMPILER=${CMAKE_CXX_COMPILER}" "-DCXX_COMPILER_ID=${CMAKE_CXX_COMPILER_ID}"
            "-DCXX_FLAGS=${compile_fail_flags}" "-DWORK_DIR=${CMAKE_CURRENT_BINARY_DIR}/compile_fail_probe"
            "-DINCLUDE_DIR=${PROJECT_SOURCE_DIR}/src/io/include"
            "-DSOURCE_DIR=${CMAKE_CURRENT_SOURCE_DIR}/cmake/compile_fail_io" -P
            "${CMAKE_CURRENT_SOURCE_DIR}/cmake/compile_fail/run.cmake"
    )
    set_tests_properties(io_compile_fail_checks PROPERTIES TIMEOUT 300)
endif()

# No nested event loop and no blocking call (plan §2.3, providers-design.md
# §2.2), no TLS certificate check turned off (§6.2), no QML text that may
# render markup (gui-design.md §3.3), nlohmann/json and zlib private to io
# (harmonics-engine.md §6.5); each gate rejects what it exists to reject.
add_test(
    NAME no_blocking_calls
    COMMAND
        ${CMAKE_COMMAND} "-DMOV_REPO=${PROJECT_SOURCE_DIR}" -P "${PROJECT_SOURCE_DIR}/cmake/CheckBlockingCalls.cmake"
)
add_test(
    NAME no_blocking_calls_rejects_violations
    COMMAND
        ${CMAKE_COMMAND} "-DMOV_REPO=${PROJECT_SOURCE_DIR}" -P
        "${CMAKE_CURRENT_SOURCE_DIR}/cmake/blocking_calls/run.cmake"
)
add_test(
    NAME no_ignore_ssl_errors
    COMMAND
        ${CMAKE_COMMAND} "-DMOV_REPO=${PROJECT_SOURCE_DIR}" -P "${PROJECT_SOURCE_DIR}/cmake/CheckIgnoreSslErrors.cmake"
)
add_test(
    NAME no_ignore_ssl_errors_rejects_violations
    COMMAND
        ${CMAKE_COMMAND} "-DMOV_REPO=${PROJECT_SOURCE_DIR}" -P
        "${CMAKE_CURRENT_SOURCE_DIR}/cmake/ignore_ssl_errors/run.cmake"
)
add_test(
    NAME qml_plain_text
    COMMAND ${CMAKE_COMMAND} "-DMOV_REPO=${PROJECT_SOURCE_DIR}" -P "${PROJECT_SOURCE_DIR}/cmake/CheckQmlPlainText.cmake"
)
add_test(
    NAME qml_plain_text_rejects_violations
    COMMAND
        ${CMAKE_COMMAND} "-DMOV_REPO=${PROJECT_SOURCE_DIR}" -P
        "${CMAKE_CURRENT_SOURCE_DIR}/cmake/qml_plain_text/run.cmake"
)
add_test(
    NAME third_party_include_gate
    COMMAND
        ${CMAKE_COMMAND} "-DMOV_REPO=${PROJECT_SOURCE_DIR}" -P
        "${PROJECT_SOURCE_DIR}/cmake/CheckThirdPartyIncludes.cmake"
)
add_test(
    NAME third_party_include_gate_rejects_violations
    COMMAND
        ${CMAKE_COMMAND} "-DMOV_REPO=${PROJECT_SOURCE_DIR}" -P
        "${CMAKE_CURRENT_SOURCE_DIR}/cmake/third_party_include/run.cmake"
)

# A package ships real station snapshots, never the empty placeholders:
# checked in the package presets (MOV_REQUIRE_STATION_SNAPSHOTS),
# the check's twin everywhere. The checker (tests/io/check_station_snapshots.cpp)
# reads each data/stations/<provider>.json.gz as the program does (decision 44).
if(MOV_REQUIRE_STATION_SNAPSHOTS)
    add_test(NAME station_snapshots_not_empty COMMAND check_station_snapshots "${PROJECT_SOURCE_DIR}/data/stations")
endif()
# A script's execute_process bypasses CMAKE_CROSSCOMPILING_EMULATOR (Wine),
# so the twin hands the emulator to run.cmake, as tests/cli does.
list(JOIN CMAKE_CROSSCOMPILING_EMULATOR "|" snapshot_checker_emulator)
add_test(
    NAME station_snapshots_not_empty_rejects_placeholders
    COMMAND
        ${CMAKE_COMMAND} "-DCHECKER=$<TARGET_FILE:check_station_snapshots>" "-DEMULATOR=${snapshot_checker_emulator}" -P
        "${CMAKE_CURRENT_SOURCE_DIR}/cmake/station_snapshots/run.cmake"
)

# netCDF-C is included only by the wrapper's sources (core-design.md 4.1),
# and the gate rejects what it exists to reject.
add_test(
    NAME netcdf_include_gate
    COMMAND
        ${CMAKE_COMMAND} "-DMOV_SOURCE_ROOT=${PROJECT_SOURCE_DIR}/src" -P
        "${PROJECT_SOURCE_DIR}/cmake/CheckNetcdfInclude.cmake"
)
add_test(
    NAME netcdf_include_gate_rejects_violations
    COMMAND
        ${CMAKE_COMMAND} "-DMOV_REPO=${PROJECT_SOURCE_DIR}" -P
        "${CMAKE_CURRENT_SOURCE_DIR}/cmake/netcdf_include/run.cmake"
)
