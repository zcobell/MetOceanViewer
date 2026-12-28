// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// read_legacy_session opens the session once, no other file, and closes it on
// every path (v4 left it open whenever something was wrong with it). Linked
// with the --wrap shims of mov_io_netcdf_tests.

#include <catch2/catch_test_macros.hpp>
#include <cstdint>
#include <filesystem>

#include "legacy_session_fixtures.hpp"
#include "mov/io/legacy_session.hpp"
#include "mov/io/read_limits.hpp"
#include "mov/test/scratch_dir.hpp"
#include "nc_counts.hpp"

namespace {

namespace counts = mov::test::nc_counts;
using mov::test::ncgen::SessionNc;

// Whether `path` was read; it is opened once and closed once either way.
bool read_once(const std::filesystem::path& path,
               const mov::io::ReadContext& ctx = {}) {
  const auto before = counts::counts();
  const bool ok = mov::io::read_legacy_session(path, ctx).has_value();
  const auto now = counts::counts();
  CHECK(now.opened - before.opened == 1);
  CHECK(now.closed - before.closed == 1);
  return ok;
}

}  // namespace

TEST_CASE("the v4 session reader opens one file and closes it (B5, B21)",
          "[io][netcdf][regression][B5][B21][linux]") {
  if constexpr (not counts::available) {
    SKIP("needs the --wrap shims (Linux)");
  }
  const mov::test::ScratchDir dir;
  // Its files are netCDF files beside it, there to be opened.
  SessionNc session;
  session.files = {"other.mvs", "s.mvs"};
  make_session_nc(dir / "other.mvs", SessionNc{});
  make_session_nc(dir / "s.mvs", session);
  CHECK(read_once(dir / "s.mvs"));

  SessionNc no_files;
  no_files.without = {"filename"};
  make_session_nc(dir / "no_files.mvs", no_files);
  CHECK_FALSE(read_once(dir / "no_files.mvs"));

  mov::io::ReadContext small;
  small.limits.max_result_bytes = 40;
  CHECK_FALSE(read_once(dir / "s.mvs", small));

  // Cancelled at each of its reads in turn, until there is none left.
  int polls = 0;
  for (int allowed = 0; allowed < 1000; ++allowed) {
    polls = allowed;
    int left = allowed;
    const mov::io::ReadContext stopping{
        .limits = {},
        .stop = mov::io::StopToken{[&left] { return left-- <= 0; }}};
    if (read_once(dir / "s.mvs", stopping)) {
      break;
    }
  }
  // Two rows of six texts, one by one; eight numbers, each at once; and what
  // is read of the chart.
  CHECK(polls == (2 * 6) + 8 + 7);
}
