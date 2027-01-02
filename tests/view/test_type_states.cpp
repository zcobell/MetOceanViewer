// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The remembered switches of the station types (mov/view/type_states.hpp;
// decision 122).

#include <catch2/catch_test_macros.hpp>

#include "mov/core/provider/networks.hpp"
#include "mov/core/provider/station_type.hpp"
#include "mov/view/type_states.hpp"
#include "mov/view/type_visibility.hpp"

namespace {

namespace core = mov::core;
namespace view = mov::view;
using ST = core::StationType;

}  // namespace

TEST_CASE("saved switches read back as they were", "[view][type_states]") {
  const core::TypeSet some{ST::usgs_stream, ST::coops_predictions};
  const view::TypeStates saved = view::with_shown({}, some);
  CHECK(saved.size() == core::app_station_types.size());
  CHECK(view::saved_types(saved, view::default_shown_types) == some);
  // All off is a choice too, not "nothing saved".
  CHECK(view::saved_types(view::with_shown({}, {}), view::default_shown_types)
            .empty());
}

TEST_CASE("a type the saved switches lack starts at its default",
          "[view][type_states]") {
  // Saved by a version without the predictions and the buoys.
  view::TypeStates older = view::with_shown({}, core::TypeSet{ST::ndbc_fixed});
  older.erase("noaa_coops.predictions");
  older.erase("ndbc.buoy");
  CHECK(view::saved_types(older, view::default_shown_types) ==
        core::TypeSet{ST::ndbc_fixed, ST::ndbc_buoy});
  CHECK(view::saved_types({}, view::default_shown_types) ==
        view::default_shown_types);
}

TEST_CASE("a later version's type is kept", "[view][type_states]") {
  const view::TypeStates saved =
      view::with_shown({{"uk-ea.tide", true}}, core::TypeSet{});
  CHECK(saved.at("uk-ea.tide"));
  CHECK(view::saved_types(saved, view::default_shown_types).empty());
}
