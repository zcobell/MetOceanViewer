// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2027 Zach Cobell

#pragma once

// The plans of every plain gauge network, for what goes through all of them.

#include "mov/core/provider/network.hpp"
#include "mov/core/provider/networks.hpp"
#include "mov/core/type_list.hpp"
#include "mov/fetch/plan/eccc.hpp"         // IWYU pragma: export
#include "mov/fetch/plan/geonet.hpp"       // IWYU pragma: export
#include "mov/fetch/plan/ioos.hpp"         // IWYU pragma: export
#include "mov/fetch/plan/jma_tides.hpp"    // IWYU pragma: export
#include "mov/fetch/plan/kartverket.hpp"   // IWYU pragma: export
#include "mov/fetch/plan/pegelonline.hpp"  // IWYU pragma: export
#include "mov/fetch/plan/qld_rivers.hpp"   // IWYU pragma: export
#include "mov/fetch/plan/qld_tides.hpp"    // IWYU pragma: export
#include "mov/fetch/plan/sa_water.hpp"     // IWYU pragma: export
#include "mov/fetch/plan/uk_ea.hpp"        // IWYU pragma: export
#include "mov/fetch/plan/vic_rivers.hpp"   // IWYU pragma: export
#include "mov/fetch/spec/gauge.hpp"

namespace mov::fetch::gauge {

static_assert(core::all_of_types(core::Networks{},
                                 []<class P>() {
                                   return not core::PlainGauge<P> or Fetched<P>;
                                 }),
              "a plain gauge network that is built has its plans");

}  // namespace mov::fetch::gauge
