// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// refresh_toast (docs/gui-design.md §4.5): the toast each way a requested
// refresh ends in, and none for a cancel.

#include <QString>
#include <catch2/catch_test_macros.hpp>
#include <optional>

#include "mov/app/refresh_outcome.hpp"
#include "mov/app/refresh_toasts.hpp"
#include "mov/app/toast.hpp"
#include "mov/fetch/thrown.hpp"
#include "mov/io/error.hpp"
#include "mov/io/station_catalog.hpp"

namespace {

using mov::app::refresh_toast;
using mov::app::Toast;
namespace io = mov::io;

io::Error write_failed() {
  return io::Error{io::FileError{
      .op = io::FileOp::open, .path = "stations/ndbc.json", .ec = {}}};
}

}  // namespace

TEST_CASE("an accepted refresh: success, or a warning when not saved",
          "[app][refresh_toast]") {
  const auto saved = refresh_toast(
      "NDBC", mov::app::RefreshAccepted{
                  .stations = 15, .previous = 2, .write_error = std::nullopt});
  REQUIRE(saved.has_value());
  CHECK(saved->kind == Toast::Kind::success);
  CHECK(saved->message.title == "The NDBC station list was updated");
  CHECK(saved->message.body == "It has 15 stations; it had 2.");
  CHECK(saved->message.details.isEmpty());
  CHECK(not saved->origin.has_value());

  const auto unsaved = refresh_toast(
      "NDBC",
      mov::app::RefreshAccepted{
          .stations = 15, .previous = 2, .write_error = write_failed()});
  REQUIRE(unsaved.has_value());
  CHECK(unsaved->kind == Toast::Kind::warning);
  CHECK(unsaved->message.title == "The NDBC station list was updated");
  CHECK(unsaved->message.body.startsWith("It has 15 stations; it had 2. "));
  CHECK(unsaved->message.body.contains("could not be saved"));
  CHECK(not unsaved->message.details.isEmpty());
}

TEST_CASE("a kept refresh: a warning with the reason", "[app][refresh_toast]") {
  const auto kept = refresh_toast(
      "USGS",
      mov::app::RefreshKept{.problem = io::RefreshRefused{io::TooFewStations{
                                .current = 10, .refreshed = 1}}});
  REQUIRE(kept.has_value());
  CHECK(kept->kind == Toast::Kind::warning);
  CHECK(kept->message.title == "The USGS station list was not updated");
  CHECK(not kept->message.body.isEmpty());
}

TEST_CASE("a cancelled refresh: no toast", "[app][refresh_toast]") {
  CHECK(not refresh_toast("NDBC", mov::app::RefreshCancelled{}));
}

TEST_CASE("a stalled refresh: a warning that names the stall's length",
          "[app][refresh_toast]") {
  const auto stalled = refresh_toast("NOAA CO-OPS", mov::app::RefreshStalled{});
  REQUIRE(stalled.has_value());
  CHECK(stalled->kind == Toast::Kind::warning);
  CHECK(stalled->message.title ==
        "The NOAA CO-OPS station list was not updated");
  // refresh_stall_timeout is two minutes.
  CHECK(stalled->message.body ==
        "Nothing arrived for 2 minutes, so the refresh was stopped. Try "
        "again later.");
}

TEST_CASE("a layer that could not be built: an error", "[app][refresh_toast]") {
  const auto oom =
      refresh_toast("USGS", mov::app::RefreshLayerFailed{
                                .thrown = mov::fetch::Thrown::out_of_memory});
  REQUIRE(oom.has_value());
  CHECK(oom->kind == Toast::Kind::error);
  CHECK(oom->message.title == "The USGS station list was not updated");
  CHECK(oom->message.body ==
        "The new list was saved but could not be shown: There was not enough "
        "memory. It is used from the next start.");
  const auto other = refresh_toast(
      "USGS",
      mov::app::RefreshLayerFailed{.thrown = mov::fetch::Thrown::other});
  REQUIRE(other.has_value());
  CHECK(other->message.body.contains("An internal error stopped it."));
}
