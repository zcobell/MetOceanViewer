# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 Zach Cobell
#
# cmake -D "MOV_REPO=<root>" -P CheckBlockingCalls.cmake
#
# Fails if a C++ file under <root>/src, tests or tools blocks a thread or
# spins a nested event loop (plan §2.3 and §7, docs/providers-design.md
# §2.2): work is chained with QFuture::then and QPromise, and the only event
# loops are each program's one `exec()` (marked `// gate: event-loop` where
# it is not metocean-data's main()) and the test driver
# mov::test::drive_until (tests/support/include/mov/test/qt_drive.hpp),
# which may use all of them. One line elsewhere may pause: io's Windows
# atomic rename between its retries, marked `// gate: bounded-retry`; and
# the chart benchmark's stall monitor, a thread of its own. One line may
# join a thread: the app's keychain thread at the application's end, marked
# `// gate: thread-join`.
#
# Only src/, tests/ and tools/ are scanned, on purpose: they hold all v5
# C++. The legacy v4 trees block by design and are frozen (plan §6 decision
# 4). The gates' own fixtures (tests/cmake/) are skipped.
# The rules apply to every layer, core and io included, on purpose: those
# are single-threaded pure functions over values (CLAUDE.md), so a wait or a
# QFuture read there is a design error too, and a false positive (a method
# of our own named result()) is cheaper to rename than an exemption to keep.
# The exec rule also hits QSqlQuery::exec, which does not block on an event
# loop (QDialog::exec does): code that needs it gets an exemption here.
# Registered as the ctest test no_blocking_calls.

cmake_minimum_required(VERSION 4.4)

include("${CMAKE_CURRENT_LIST_DIR}/SourceScan.cmake")

if(NOT MOV_REPO)
    message(FATAL_ERROR "MOV_REPO is not set")
endif()

# A name starts (ends) here: not preceded (followed) by an identifier character.
set(start "(^|[^A-Za-z0-9_])")
set(end "($|[^A-Za-z0-9_])")
set(driver "^tests/support/include/mov/test/qt_drive\\.hpp$")

# Nested event loops.
set(event_loop_regex "QEventLoop|processEvents|sendPostedEvents")
# Qt's synchronous waits (QNetworkReply, QThreadPool, QIODevice, QProcess,
# QTcpServer: waitForFinished, waitForDone, waitForReadyRead, ...) and
# QTest's (qWait, qWaitFor, qWaitForWindowExposed, qSleep, QTRY_*).
set(wait_for_regex "waitFor[A-Z]|qWait|qSleep|QTRY_")
# QThread::sleep/msleep/usleep, std::this_thread::sleep_for/sleep_until,
# POSIX sleep/usleep/nanosleep, Win32 Sleep.
set(sleep_regex "${start}(m|u|nano)?[Ss]leep(_for|_until)?[ \t]*\\(")
# Reading a QFuture blocks until it is ready.
set(future_result_regex "([.>]|::)[ \t]*(result|results|resultAt|takeResult)[ \t]*\\(")
# QThread::wait, condition variables, latches, barriers, semaphores,
# atomics, std::future::wait.
set(blocking_wait_regex
    "([.>]|::)[ \t]*(wait|wait_for|wait_until|arrive_and_wait|acquire|try_acquire_for|try_acquire_until)[ \t]*\\("
)
set(synchronizer_regex "QFutureSynchronizer|QSemaphore|QtConcurrent::blocking")
# std::future::get blocks; QFuture and QPromise replace the std types.
set(std_future_regex "std::(future|shared_future|async|promise|packaged_task)${end}")
# Threads and their synchronization, as types (std::thread::id and
# hardware_concurrency stay usable): work runs on QtConcurrent's pool.
set(std_thread_regex
    "std::(j?thread|latch|barrier|counting_semaphore|binary_semaphore|condition_variable(_any)?)($|[^A-Za-z0-9_:])"
)
# QNetworkAccessManager answering on the calling thread.
set(sync_request_regex "SynchronousRequestAttribute")
# A signal that blocks its sender until the receiver's thread ran the slot.
set(blocking_connection_regex "BlockingQueuedConnection")
# QCoreApplication::exec, QEventLoop::exec, QDialog::exec, QSqlQuery::exec.
set(exec_regex "${start}exec[ \t]*\\(")
set(rules
    event_loop
    wait_for
    sleep
    future_result
    blocking_wait
    synchronizer
    std_future
    std_thread
    sync_request
    blocking_connection
    exec
)
foreach(rule IN LISTS rules)
    set(${rule}_allowed "${driver}")
endforeach()
# io's projection test starts threads to check that each gets its own PROJ
# context (docs/core-design.md §5.9).
set(std_thread_allowed "${driver}|^tests/io/test_projection\\.cpp$")
# A continuation moves its finished future's result out through the one
# helper that refuses an unfinished future (docs/providers-design.md §6.4).
set(future_result_allowed "${driver}|^src/providers/include/mov/providers/take_finished\\.hpp$")
# Each program runs its event loop once: metocean-data in its main(), the
# application in ui::run_application's one marked call (docs/gui-design.md
# §4.1), a benchmark (tools/bench) in its main()'s marked call.
set(exec_allowed "${driver}|^src/cli/main\\.cpp$")
set(exec_marker "// gate: event-loop")
set(exec_marker_paths "^src/ui/application\\.cpp$|^tools/bench/[^/]+/main\\.cpp$")
# The chart benchmark's stall monitor is a thread of its own that pauses
# between looks at the GUI thread's progress and ends the process when that
# stopped (tools/bench/chart_bench/stall_monitor.hpp): the whole file, which
# does nothing else.
set(stall_monitor "^tools/bench/chart_bench/stall_monitor\\.(cpp|hpp)$")
set(std_thread_allowed "${std_thread_allowed}|${stall_monitor}")
set(sleep_allowed "${driver}|${stall_monitor}")
# The Windows atomic rename retries a file another process holds open, with a
# bounded pause (docs/core-design.md §4.4) on a worker thread: only its
# marked line.
set(sleep_marker "// gate: bounded-retry")
set(sleep_marker_paths "^src/io/atomic_file\\.cpp$")
# The keychain thread (docs/gui-design.md §4.12) is joined once, when the
# QCoreApplication is destroyed: QtKeychain needs a thread with its own
# event loop, so the join is a QThread's, not a QThreadPool destructor's.
# Only its marked line, and exactly one.
set(blocking_wait_marker "// gate: thread-join")
set(blocking_wait_marker_paths "^src/app/keychain_thread\\.cpp$")

mov_scan_banned(violations ROOT "${MOV_REPO}" DIRS src tests tools EXCLUDE "^tests/cmake/" RULES ${rules})
# The marker exempts one join, not every join a later edit marks: the file
# must hold exactly one marked line.
set(join_file "src/app/keychain_thread.cpp")
set(join_marks 0)
if(EXISTS "${MOV_REPO}/${join_file}")
    file(STRINGS "${MOV_REPO}/${join_file}" marked_lines REGEX "${blocking_wait_marker}")
    list(LENGTH marked_lines join_marks)
endif()
if(NOT join_marks EQUAL 1)
    string(
        APPEND violations
        "\n  ${join_file}: [blocking_wait] ${join_marks} lines marked `${blocking_wait_marker}`; exactly one may join"
    )
    string(STRIP "${violations}" violations)
endif()

if(violations)
    message(
        FATAL_ERROR
        "Blocking call or nested event loop. Chain work with QFuture::then; a test runs the event loop "
        "only through mov::test::drive_until (tests/support/include/mov/test/qt_drive.hpp); see "
        "docs/providers-design.md §2.2.\n  ${violations}"
    )
endif()
message(STATUS "No blocking calls or nested event loops under ${MOV_REPO}/src, tests and tools")
