// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2027 Zach Cobell

#pragma once

#include <algorithm>
#include <concepts>
#include <cstddef>
#include <string_view>

#include "mov/core/provider/network_facts.hpp"
#include "mov/core/station.hpp"

namespace mov::core {

/// A network whose stations each offer a short list of series, each on a datum
/// of its own, and that is served by the code all such networks share
/// (mov/core/provider/gauge.hpp). CO-OPS, USGS and NDBC have code of their
/// own. Where `built` is false the network is in EveryNetwork and not in
/// Networks: its names are taken, and nothing offers it.
template <class P>
concept PlainGauge = Provider<P> and requires {
  { P::facts } -> std::convertible_to<NetworkFacts>;
  { P::built } -> std::convertible_to<bool>;
  requires P::plain_gauge;
};

/// The longest id of a plain gauge network.
inline constexpr std::size_t max_gauge_id_bytes = 80;

/// What every valid_id of a plain gauge network asks at least: printable ASCII
/// without a comma (the command line splits lists of ids at commas), at most
/// max_gauge_id_bytes of it, not empty. Spaces and slashes are in order: a
/// URL and a file name escape them.
[[nodiscard]] constexpr bool is_plain_gauge_id(std::string_view id) noexcept {
  return not id.empty() and id.size() <= max_gauge_id_bytes and
         std::ranges::all_of(
             id, [](char c) { return c >= ' ' and c <= '~' and c != ','; });
}

}  // namespace mov::core
