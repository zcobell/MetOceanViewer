// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <algorithm>

#include "mov/core/provider/networks.hpp"
#include "mov/core/provider/station_type.hpp"
#include "mov/core/station.hpp"

namespace mov::test {

/// The provider's station types, as a set.
[[nodiscard]] constexpr core::TypeSet types_of(core::DataSource s) noexcept {
  return std::ranges::fold_left(
      core::app_station_types, core::TypeSet{},
      [s](core::TypeSet set, core::StationType t) {
        return core::source_of(t) == s ? set | core::TypeSet{t} : set;
      });
}

}  // namespace mov::test
