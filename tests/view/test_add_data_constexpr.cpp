// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// Add data's rules (mov/view/add_data.hpp; docs/gui-design.md section 4.9,
// decisions 55, 74, 83): the route of each kind of file, the pending
// states, and when a batch is added without the dialog.

#include <array>
#include <catch2/catch_test_macros.hpp>
#include <span>

#include "mov/io/file_type.hpp"
#include "mov/view/add_data.hpp"

namespace view = mov::view;
using mov::io::FileType;
using view::AddOutcome;
using view::AddRoute;
using view::AddStatus;

TEST_CASE("each kind of file has its route", "[view][add_data]") {
  STATIC_REQUIRE(view::file_kind(FileType::station_netcdf).route ==
                 AddRoute::read_netcdf);
  STATIC_REQUIRE(view::file_kind(FileType::foreign_cf_netcdf).route ==
                 AddRoute::read_netcdf);
  STATIC_REQUIRE(view::file_kind(FileType::legacy_station_netcdf).route ==
                 AddRoute::read_netcdf);
  STATIC_REQUIRE(view::file_kind(FileType::imeds).route == AddRoute::read_text);
  STATIC_REQUIRE(view::file_kind(FileType::hwm_csv).route ==
                 AddRoute::read_marks);
  STATIC_REQUIRE(view::is_read(AddRoute::read_marks));
  STATIC_REQUIRE(view::file_kind(FileType::adcirc_netcdf).route ==
                 AddRoute::inspect_netcdf);
  STATIC_REQUIRE(view::file_kind(FileType::adcirc_ascii).route ==
                 AddRoute::inspect_text);
  STATIC_REQUIRE(view::is_read(AddRoute::inspect_text));
  STATIC_REQUIRE_FALSE(view::reads_at_once(AddRoute::inspect_text));
  STATIC_REQUIRE_FALSE(view::is_read(AddRoute::later));
  STATIC_REQUIRE(view::file_kind(FileType::legacy_session).route ==
                 AddRoute::import_legacy_session);
  STATIC_REQUIRE_FALSE(view::reads_at_once(AddRoute::import_legacy_session));
  for (const FileType kind : {FileType::dflow_netcdf, FileType::session}) {
    CHECK(view::file_kind(kind).route == AddRoute::later);
    CHECK_FALSE(view::file_kind(kind).reason.empty());
  }
  for (const FileType kind :
       {FileType::unrecognized_text, FileType::unsupported_netcdf,
        FileType::other_format_netcdf}) {
    CHECK(view::file_kind(kind).route == AddRoute::unreadable);
    CHECK_FALSE(view::file_kind(kind).reason.empty());
  }
  // Which of the two sessions it is, the list says.
  STATIC_REQUIRE(view::file_kind(FileType::session).label ==
                 "MetOceanViewer session");
  STATIC_REQUIRE(view::file_kind(FileType::legacy_session).label ==
                 "MetOceanViewer 4 session");
  STATIC_REQUIRE(view::file_kind(FileType::imeds).label == "IMEDS");
  STATIC_REQUIRE(view::file_kind(FileType::imeds).reason.empty());
}

TEST_CASE("the pending states", "[view][add_data]") {
  STATIC_REQUIRE(view::pending(AddStatus::queued));
  STATIC_REQUIRE(view::pending(AddStatus::detecting));
  STATIC_REQUIRE(view::pending(AddStatus::reading));
  // Nothing of it is under way: no file behind it waits.
  STATIC_REQUIRE_FALSE(view::pending(AddStatus::needs_options));
  STATIC_REQUIRE_FALSE(view::pending(AddStatus::added));
  STATIC_REQUIRE_FALSE(view::pending(AddStatus::later));
  STATIC_REQUIRE_FALSE(view::pending(AddStatus::unreadable));
  STATIC_REQUIRE_FALSE(view::pending(AddStatus::folder));
  STATIC_REQUIRE_FALSE(view::pending(AddStatus::cancelled));
  STATIC_REQUIRE_FALSE(view::pending(AddStatus::imported));
  STATIC_REQUIRE_FALSE(view::pending(AddStatus::missing));
  STATIC_REQUIRE_FALSE(view::pending(AddStatus::elsewhere));
}

namespace {

constexpr AddOutcome added{.status = AddStatus::added, .warnings = 0};
constexpr AddOutcome warned{.status = AddStatus::added, .warnings = 2};
constexpr AddOutcome reading{.status = AddStatus::reading, .warnings = 0};
constexpr AddOutcome asking{.status = AddStatus::needs_options, .warnings = 0};
constexpr AddOutcome cancelled{.status = AddStatus::cancelled, .warnings = 0};
constexpr AddOutcome later{.status = AddStatus::later, .warnings = 0};
constexpr AddOutcome broken{.status = AddStatus::unreadable, .warnings = 0};
constexpr AddOutcome folder{.status = AddStatus::folder, .warnings = 0};

}  // namespace

TEST_CASE("the dialog opens for warnings, errors and kinds not read",
          "[view][add_data]") {
  STATIC_REQUIRE_FALSE(view::needs_dialog(added));
  STATIC_REQUIRE_FALSE(view::needs_dialog(reading));
  STATIC_REQUIRE_FALSE(view::needs_dialog(cancelled));
  STATIC_REQUIRE(view::needs_dialog(warned));
  STATIC_REQUIRE(view::needs_dialog(asking));
  STATIC_REQUIRE(view::needs_dialog(later));
  STATIC_REQUIRE(view::needs_dialog(broken));
  STATIC_REQUIRE(view::needs_dialog(folder));
  // What a session has that is not taken over is a warning of it.
  STATIC_REQUIRE_FALSE(
      view::needs_dialog({.status = AddStatus::imported, .warnings = 0}));
  STATIC_REQUIRE(
      view::needs_dialog({.status = AddStatus::imported, .warnings = 1}));
  STATIC_REQUIRE(
      view::needs_dialog({.status = AddStatus::missing, .warnings = 0}));
  STATIC_REQUIRE(
      view::needs_dialog({.status = AddStatus::elsewhere, .warnings = 0}));
}

TEST_CASE("a batch is added silently only when every file was (decision 55)",
          "[view][add_data]") {
  STATIC_REQUIRE(view::adds_silently(std::array{added}));
  STATIC_REQUIRE(view::adds_silently(std::array{added, added, cancelled}));
  STATIC_REQUIRE(view::adds_silently(std::array{cancelled}));
  STATIC_REQUIRE_FALSE(view::adds_silently(std::array{added, reading}));
  STATIC_REQUIRE_FALSE(view::adds_silently(std::array{added, warned}));
  STATIC_REQUIRE_FALSE(view::adds_silently(std::array{added, asking}));
  STATIC_REQUIRE_FALSE(view::adds_silently(std::array{added, later}));
  STATIC_REQUIRE_FALSE(view::adds_silently(std::array{broken}));
  STATIC_REQUIRE_FALSE(view::adds_silently(std::array{folder, added}));
  STATIC_REQUIRE_FALSE(view::adds_silently(std::span<const AddOutcome>{}));
}
