// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// refresh_toast (docs/gui-design.md §4.5): the toast each way a requested
// refresh ends in, and none for a cancel.

#include <QString>
#include <catch2/catch_test_macros.hpp>
#include <optional>
#include <utility>

#include "mov/app/catalog_refresher.hpp"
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

/// The toast, which must be there.
Toast required(std::optional<Toast> toast) {
  REQUIRE(toast.has_value());
  return std::move(toast).value_or(
      Toast{.kind = Toast::Kind::info, .message = {}, .origin = std::nullopt});
}

io::Error write_failed() {
  return io::Error{io::FileError{
      .op = io::FileOp::open, .path = "stations/ndbc.json", .ec = {}}};
}

}  // namespace

TEST_CASE("an accepted refresh: success, or a warning when not saved",
          "[app][refresh_toast]") {
  const Toast saved = required(refresh_toast(
      "NDBC", mov::app::RefreshAccepted{
                  .stations = 15, .previous = 2, .write_error = std::nullopt}));
  CHECK(saved.kind == Toast::Kind::success);
  CHECK(saved.message.title == "The NDBC station list was updated");
  CHECK(saved.message.body == "It has 15 stations; it had 2.");
  CHECK(saved.message.details.isEmpty());
  CHECK(not saved.origin.has_value());

  const Toast unsaved = required(refresh_toast(
      "NDBC",
      mov::app::RefreshAccepted{
          .stations = 15, .previous = 2, .write_error = write_failed()}));
  CHECK(unsaved.kind == Toast::Kind::warning);
  CHECK(unsaved.message.title == "The NDBC station list was updated");
  CHECK(unsaved.message.body.startsWith("It has 15 stations; it had 2. "));
  CHECK(unsaved.message.body.contains("could not be saved"));
  CHECK(not unsaved.message.details.isEmpty());
}

TEST_CASE("a kept refresh: a warning with the reason", "[app][refresh_toast]") {
  const Toast kept = required(refresh_toast(
      "USGS",
      mov::app::RefreshKept{.problem = io::RefreshRefused{io::TooFewStations{
                                .current = 10, .refreshed = 1}}}));
  CHECK(kept.kind == Toast::Kind::warning);
  CHECK(kept.message.title == "The USGS station list was not updated");
  CHECK(not kept.message.body.isEmpty());
}

TEST_CASE("a cancelled refresh: no toast", "[app][refresh_toast]") {
  CHECK(not refresh_toast("NDBC", mov::app::RefreshCancelled{}));
}

TEST_CASE("a stalled refresh: a warning that names the stall's length",
          "[app][refresh_toast]") {
  const Toast stalled =
      required(refresh_toast("NOAA CO-OPS", mov::app::RefreshStalled{}));
  CHECK(stalled.kind == Toast::Kind::warning);
  CHECK(stalled.message.title ==
        "The NOAA CO-OPS station list was not updated");
  // refresh_stall_timeout is two minutes.
  CHECK(stalled.message.body ==
        "Nothing arrived for 2 minutes, so the refresh was stopped. Try "
        "again later.");
}

TEST_CASE("a refresh that gets no further says so", "[app][refresh_toast]") {
  const Toast stalled = required(refresh_toast(
      "NOAA CO-OPS",
      mov::app::RefreshStalled{.rule = mov::app::StallRule::no_progress}));
  CHECK(stalled.message.body ==
        "It got no further for 15 minutes, so the refresh was stopped. Try "
        "again later.");
}

TEST_CASE("a layer that could not be built: an error", "[app][refresh_toast]") {
  const Toast oom = required(
      refresh_toast("USGS", mov::app::RefreshLayerFailed{
                                .thrown = mov::fetch::Thrown::out_of_memory}));
  CHECK(oom.kind == Toast::Kind::error);
  CHECK(oom.message.title == "The USGS station list was not updated");
  CHECK(oom.message.body ==
        "The new list was saved but could not be shown: There was not enough "
        "memory. It is used from the next start.");
  const Toast other =
      required(refresh_toast("USGS", mov::app::RefreshLayerFailed{
                                         .thrown = mov::fetch::Thrown::other}));
  CHECK(other.message.body.contains("An internal error stopped it."));
}

TEST_CASE("Settings tells each provider's refresh in one sentence",
          "[app][refresh_toast]") {
  using mov::app::ProviderRefresh;
  using mov::app::refresh_status;
  using mov::app::RefreshRunning;
  using mov::app::RefreshTrigger;
  CHECK(refresh_status(ProviderRefresh{}) == "Not refreshed this session.");
  CHECK(refresh_status(ProviderRefresh{
            .running = RefreshRunning{.trigger = RefreshTrigger::background,
                                      .progress = std::nullopt},
            .last = std::nullopt,
            .last_request = std::nullopt}) == "Refreshing in the background.");
  CHECK(refresh_status(ProviderRefresh{
            .running = RefreshRunning{.trigger = RefreshTrigger::requested,
                                      .progress = std::nullopt},
            .last = std::nullopt,
            .last_request = std::nullopt}) == "Refreshing.");
  CHECK(refresh_status(ProviderRefresh{
            .running =
                RefreshRunning{.trigger = RefreshTrigger::requested,
                               .progress = std::nullopt,
                               .phase = mov::app::RefreshPhase::installing},
            .last = std::nullopt,
            .last_request = std::nullopt}) == "Updating the map.");
  const auto ended = [](mov::app::RefreshOutcome outcome) {
    return refresh_status(ProviderRefresh{.running = std::nullopt,
                                          .last = std::move(outcome),
                                          .last_request = std::nullopt});
  };
  CHECK(ended(mov::app::RefreshAccepted{
            .stations = 15, .previous = 2, .write_error = std::nullopt}) ==
        "Updated this session: 15 stations.");
  CHECK(ended(mov::app::RefreshAccepted{
                  .stations = 15, .previous = 2, .write_error = write_failed()})
            .endsWith("Not saved: the next start uses the old list."));
  CHECK(ended(mov::app::RefreshKept{.problem =
                                        io::RefreshRefused{io::TooFewStations{
                                            .current = 10, .refreshed = 1}}})
            .startsWith("Not updated. "));
  CHECK(ended(mov::app::RefreshCancelled{}) ==
        "The last refresh was cancelled.");
  CHECK(ended(mov::app::RefreshStalled{}).startsWith("Not updated"));
  CHECK(ended(mov::app::RefreshLayerFailed{.thrown =
                                               mov::fetch::Thrown::other}) ==
        "Updated, but shown only from the next start.");
  CHECK(refresh_status(ProviderRefresh{
            .running = std::nullopt,
            .last = mov::app::RefreshCancelled{},
            .last_request = mov::app::RefreshStart::stopping}) ==
        "A refresh was stopping; try again.");
  CHECK(refresh_status(ProviderRefresh{
            .running = std::nullopt,
            .last = std::nullopt,
            .last_request = mov::app::RefreshStart::no_catalog}) ==
        "No station list is loaded yet to refresh.");
}
