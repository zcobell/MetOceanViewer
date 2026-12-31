// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// Add data's file chooser filters (mov/view/add_data.hpp): from the kinds
// that are read, not a list of its own.

#include <catch2/catch_test_macros.hpp>
#include <string>
#include <vector>

#include "mov/view/add_data.hpp"

TEST_CASE("the chooser's filters are the read kinds' patterns, each once",
          "[view][add_data]") {
  CHECK(mov::view::add_name_filters() ==
        std::vector<std::string>{
            "Station files (*.nc *.nc4 *.imeds *.txt *.dat *.61 *.62 *.71 *.72 "
            "*.91 *.csv)",
            "MetOceanViewer 4 sessions (*.mvs)", "All files (*)"});
  CHECK(mov::view::legacy_session_name_filters() ==
        std::vector<std::string>{"MetOceanViewer 4 sessions (*.mvs)",
                                 "All files (*)"});
}
