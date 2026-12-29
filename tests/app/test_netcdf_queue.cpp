// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The netCDF queue (mov/app/netcdf_queue.hpp; docs/gui-design.md §3.4,
// §4.9): detection of real files, detection ahead of reads, a reader's
// limits, error and throw, a per-task stop, and destruction with a read
// running. A reader that must keep running spins on an atomic and polls its
// stop token (the no_blocking_calls gate allows no wait); the test waits
// only through drive_until.

#include <QFuture>
#include <QObject>
#include <atomic>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <expected>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <system_error>
#include <thread>
#include <utility>
#include <variant>
#include <vector>

#include "mov/app/netcdf_queue.hpp"
#include "mov/core/station_table.hpp"
#include "mov/core/stop_token.hpp"
#include "mov/fetch/thrown.hpp"
#include "mov/io/error.hpp"
#include "mov/io/file_type.hpp"
#include "mov/io/imeds.hpp"
#include "mov/io/read_limits.hpp"
#include "mov/io/station_netcdf.hpp"
#include "mov/providers/take_finished.hpp"
#include "mov/test/fixture.hpp"
#include "mov/test/qt_drive.hpp"
#include "mov/test/scratch_dir.hpp"

namespace {

using namespace std::chrono_literals;
using mov::app::NetcdfQueue;
using mov::app::QueuedRead;
using mov::app::ReadError;
using mov::providers::take_finished;
namespace io = mov::io;

template <class T>
[[nodiscard]] T finished(QFuture<T> future) {
  REQUIRE(mov::test::drive_until([&] { return future.isFinished(); }, 30s));
  REQUIRE(not future.isCanceled());
  return take_finished(future);
}

/// A reader that runs until released or stopped; ok(true) when released.
struct Spinner {
  std::shared_ptr<std::atomic<bool>> started =
      std::make_shared<std::atomic<bool>>(false);
  std::shared_ptr<std::atomic<bool>> released =
      std::make_shared<std::atomic<bool>>(false);
  std::shared_ptr<std::atomic<bool>> stopped =
      std::make_shared<std::atomic<bool>>(false);

  [[nodiscard]] auto reader() const {
    return [started = started, released = released, stopped = stopped](
               const io::ReadContext& ctx) -> std::expected<bool, io::Error> {
      *started = true;
      while (not *released) {
        if (ctx.stop.stop_requested()) {
          *stopped = true;
          return false;
        }
        std::this_thread::yield();
      }
      return true;
    };
  }
};

}  // namespace

TEST_CASE("the netCDF queue detects files", "[app][netcdf_queue]") {
  NetcdfQueue queue;
  const auto imeds = finished(
      queue.detect(mov::test::fixture("io/imeds/msl_small.imeds")).result);
  REQUIRE(imeds);
  CHECK(io::file_type_of(*imeds) == io::FileType::imeds);

  const auto adcirc = finished(
      queue.detect(mov::test::fixture("io/adcirc/elevation_small.txt")).result);
  REQUIRE(adcirc);
  CHECK(io::file_type_of(*adcirc) == io::FileType::adcirc_ascii);

  const mov::test::ScratchDir dir;
  const auto missing = finished(queue.detect(dir / "missing.nc").result);
  REQUIRE(not missing);
  const auto* error = std::get_if<io::Error>(&missing.error());
  REQUIRE(error != nullptr);
  CHECK(std::holds_alternative<io::FileError>(*error));
}

TEST_CASE("a detection goes ahead of the reads not yet running",
          "[app][netcdf_queue]") {
  NetcdfQueue queue;
  const Spinner first;
  const auto running = queue.read(first.reader());
  REQUIRE(mov::test::drive_until([&] { return first.started->load(); }, 30s));

  // Queued before the detection; set before the first read is released,
  // so the queue's thread sees it (the release is the atomic store).
  auto detection_future = std::make_shared<QFuture<void>>();
  const auto earlier =
      queue.read([detection_future](
                     const io::ReadContext&) -> std::expected<bool, io::Error> {
        return detection_future->isFinished();
      });
  const auto detection =
      queue.detect(mov::test::fixture("io/imeds/msl_small.imeds"));
  *detection_future = QFuture<void>{detection.result};
  *first.released = true;

  CHECK(finished(running.result) == true);
  REQUIRE(finished(detection.result));
  // The read queued first found the detection done when it started.
  CHECK(finished(earlier.result) == true);
}

TEST_CASE("a reader gets its limits, and its error comes back",
          "[app][netcdf_queue]") {
  NetcdfQueue queue;
  const io::ReadLimits limits{.max_elements = 7};
  const auto seen =
      finished(queue
                   .read(
                       [](const io::ReadContext& ctx)
                           -> std::expected<std::size_t, io::Error> {
                         return ctx.limits.max_elements;
                       },
                       limits)
                   .result);
  CHECK(seen == 7);

  const auto failed = finished(
      queue
          .read([](const io::ReadContext&) -> std::expected<int, io::Error> {
            return std::unexpected{io::Error{io::FileError{
                .op = io::FileOp::open, .path = "x.nc", .ec = {}}}};
          })
          .result);
  REQUIRE(not failed);
  CHECK(std::holds_alternative<io::Error>(failed.error()));
}

TEST_CASE("a reader that throws gives Thrown", "[app][netcdf_queue]") {
  NetcdfQueue queue;
  const auto thrown = finished(
      queue
          .read([](const io::ReadContext&) -> std::expected<int, io::Error> {
            throw std::runtime_error{"a bug"};
          })
          .result);
  REQUIRE(not thrown);
  CHECK(thrown.error() == ReadError{mov::fetch::Thrown::other});
}

TEST_CASE("a stop takes a queued read out and stops the running one",
          "[app][netcdf_queue]") {
  NetcdfQueue queue;
  const Spinner first;
  const auto running = queue.read(first.reader());
  REQUIRE(mov::test::drive_until([&] { return first.started->load(); }, 30s));
  std::atomic<bool> queued_ran{false};
  const auto queued = queue.read(
      [&queued_ran](const io::ReadContext&) -> std::expected<int, io::Error> {
        queued_ran = true;
        return 1;
      });
  queued.stop.cancel();
  CHECK(queued.result.isCanceled());  // at once, without the queue's thread

  running.stop.cancel();
  REQUIRE(
      mov::test::drive_until([&] { return running.result.isFinished(); }, 30s));
  CHECK(running.result.isCanceled());
  CHECK(first.stopped->load());
  CHECK(not queued_ran.load());
}

TEST_CASE("cancel_all stops the running read and drops the rest",
          "[app][netcdf_queue]") {
  NetcdfQueue queue;
  const Spinner first;
  const auto running = queue.read(first.reader());
  REQUIRE(mov::test::drive_until([&] { return first.started->load(); }, 30s));
  const auto queued =
      queue.read([](const io::ReadContext&) -> std::expected<int, io::Error> {
        return 1;
      });
  queue.cancel_all();
  CHECK(queued.result.isCanceled());
  REQUIRE(
      mov::test::drive_until([&] { return running.result.isFinished(); }, 30s));
  CHECK(running.result.isCanceled());
  CHECK(first.stopped->load());
  // The queue still takes work.
  const auto after =
      queue.read([](const io::ReadContext&) -> std::expected<int, io::Error> {
        return 2;
      });
  CHECK(finished(after.result) == QueuedRead<int>{2});
}

TEST_CASE("destroying the queue stops the running read and drops the rest",
          "[app][netcdf_queue]") {
  const Spinner first;
  std::optional<QFuture<QueuedRead<bool>>> running;
  std::optional<QFuture<QueuedRead<int>>> queued;
  {
    NetcdfQueue queue;
    running = queue.read(first.reader()).result;
    REQUIRE(mov::test::drive_until([&] { return first.started->load(); }, 30s));
    queued =
        queue
            .read([](const io::ReadContext&) -> std::expected<int, io::Error> {
              return 1;
            })
            .result;
  }  // the join waits for the read to see its stop
  CHECK(first.stopped->load());
  CHECK(running->isFinished());
  CHECK(running->isCanceled());
  CHECK(queued->isFinished());
  CHECK(queued->isCanceled());
}

namespace {

/// One station's three values.
[[nodiscard]] std::shared_ptr<const mov::core::StationTable> small_table() {
  auto read = io::read_imeds(mov::test::fixture("io/imeds/msl_small.imeds"),
                             io::ReadContext{});
  REQUIRE(read);
  return std::make_shared<const mov::core::StationTable>(
      std::move(read->value.table));
}

constexpr std::chrono::sys_seconds made_at{
    std::chrono::sys_days{std::chrono::year{2026} / 12 / 24}};

}  // namespace

TEST_CASE("the netCDF queue writes a station file", "[app][netcdf_queue]") {
  const mov::test::ScratchDir dir;
  NetcdfQueue queue;
  const auto written = finished(
      queue.write(small_table(), {}, dir / "a.nc", made_at, {}).result);
  REQUIRE(written.has_value());
  const auto read =
      io::read_station_netcdf(dir / "a.nc", io::AllStations{}, {});
  REQUIRE(read.has_value());
  CHECK(read->value.table.total_samples() == small_table()->total_samples());

  const auto failed = finished(
      queue.write(small_table(), {}, dir.path() / "gone" / "a.nc", made_at, {})
          .result);
  REQUIRE(not failed.has_value());
  CHECK(
      failed.error() ==
      ReadError{io::Error{io::FileError{
          .op = io::FileOp::create,
          .path = dir.path() / "gone" / "a.nc",
          .ec = std::make_error_code(std::errc::no_such_file_or_directory)}}});
}

TEST_CASE("a write on the queue hears its caller's stop and its own",
          "[app][netcdf_queue]") {
  const mov::test::ScratchDir dir;
  mov::test::write_bytes(dir / "a.nc", "old");
  NetcdfQueue queue;
  // The caller's: a value, so its continuation runs.
  const auto stopped =
      finished(queue
                   .write(small_table(), {}, dir / "a.nc", made_at,
                          mov::core::StopToken{[] { return true; }})
                   .result);
  REQUIRE(not stopped.has_value());
  CHECK(stopped.error() == ReadError{io::Error{io::Cancelled{}}});
  // Asked before anything else: not even a table nobody can write is looked at.
  const auto unread =
      finished(queue
                   .write(std::make_shared<const mov::core::StationTable>(), {},
                          dir / "a.nc", made_at,
                          mov::core::StopToken{[] { return true; }})
                   .result);
  REQUIRE(not unread.has_value());
  CHECK(unread.error() == ReadError{io::Error{io::Cancelled{}}});

  // The queue's, at its first poll of the caller's: before the rename.
  auto cancel = std::make_shared<std::atomic<bool>>(false);
  const auto dropped = queue.write(small_table(), {}, dir / "a.nc", made_at,
                                   mov::core::StopToken{[&queue, cancel] {
                                     if (not cancel->exchange(true)) {
                                       queue.cancel_all();
                                     }
                                     return false;
                                   }});
  REQUIRE(
      mov::test::drive_until([&] { return dropped.result.isFinished(); }, 30s));
  CHECK(dropped.result.isCanceled());
  CHECK(mov::test::read_bytes(dir / "a.nc") == "old");
  CHECK(mov::test::entry_names(dir.path()) == std::vector<std::string>{"a.nc"});
}
