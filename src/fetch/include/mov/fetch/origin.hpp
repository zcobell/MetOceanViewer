// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

// The origins fetch keys its policies by: io's
// (`mov/io/wire/origin_table.hpp`), one row each.

#include <algorithm>
#include <array>

#include "mov/io/wire/origin.hpp"

namespace mov::fetch {

using io::wire::Origin;

/// Every origin, in enumerator order.
inline constexpr auto every_origin = [] {
  std::array<Origin, io::wire::origin_table.size()> out{};
  std::ranges::transform(io::wire::origin_table, out.begin(),
                         &io::wire::OriginRow::origin);
  return out;
}();

}  // namespace mov::fetch
