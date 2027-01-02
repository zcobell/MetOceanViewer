// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2027 Zach Cobell

#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <optional>
#include <string_view>

#include "mov/core/provider/coops.hpp"
#include "mov/core/provider/eccc.hpp"
#include "mov/core/provider/geonet.hpp"
#include "mov/core/provider/ioos.hpp"
#include "mov/core/provider/jma_tides.hpp"
#include "mov/core/provider/kartverket.hpp"
#include "mov/core/provider/network.hpp"
#include "mov/core/provider/pegelonline.hpp"
#include "mov/core/provider/qld_rivers.hpp"
#include "mov/core/provider/qld_tides.hpp"
#include "mov/core/provider/sa_water.hpp"
#include "mov/core/provider/station_type.hpp"
#include "mov/core/provider/uk_ea.hpp"
#include "mov/core/provider/vic_rivers.hpp"
#include "mov/core/station.hpp"
#include "mov/core/type_list.hpp"

/// The networks, once. Every other list of them (the catalogs, the requests,
/// the fetches, the command line) is made from Networks.
namespace mov::core {

namespace detail {

template <class P>
struct IsBuilt {
  static constexpr bool value = P::built;
};

template <class P>
struct IsInTheApp {
  static constexpr bool value = P::built and not PlainGauge<P>;
};

}  // namespace detail

/// Every network, built or not, in the order lists show them. A new one goes
/// last.
using EveryNetwork =
    TypeList<provider::Coops, provider::Usgs, provider::Ndbc,
             provider::Kartverket, provider::Pegelonline, provider::UkEa,
             provider::Eccc, provider::JmaTides, provider::Ioos,
             provider::Geonet, provider::QldRivers, provider::QldTides,
             provider::VicRivers, provider::SaWater>;

/// The networks that the program serves.
using Networks = filter_types<EveryNetwork, detail::IsBuilt>;

/// Those of them that the app shows and a session can hold: the plain gauges
/// are served on the command line alone until the panel has their menus.
/// Then this is Networks.
using AppNetworks = filter_types<EveryNetwork, detail::IsInTheApp>;

/// The station types of AppNetworks, in enumerator order, which starts with
/// them.
inline constexpr auto app_station_types = [] {
  constexpr auto is_shown = [](StationType type) {
    return any_of_types(AppNetworks{}, [type]<class P>() {
      return P::source == source_of(type);
    });
  };
  std::array<StationType, static_cast<std::size_t>(std::ranges::count_if(
                              every_station_type, is_shown))>
      types{};
  std::ranges::copy_if(every_station_type, types.begin(), is_shown);
  return types;
}();
static_assert(indexed_by_enumerator(app_station_types));

/// Whether the program knows `source`: a network that is not built is as
/// unknown to it as one of a newer program, in every file it reads. What is no
/// network (a harmonics file, a model, the user) is always known.
[[nodiscard]] constexpr bool is_served(DataSource source) noexcept {
  return not any_of_types(EveryNetwork{}, [source]<class P>() {
    return P::source == source and not P::built;
  });
}

/// The source that `token` names, of those the program serves.
[[nodiscard]] constexpr std::optional<DataSource> parse_served_source(
    std::string_view token) noexcept {
  const auto source = parse_data_source(token);
  return source and is_served(*source) ? source : std::nullopt;
}

}  // namespace mov::core
