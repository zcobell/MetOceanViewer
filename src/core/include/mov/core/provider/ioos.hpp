// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2027 Zach Cobell

#pragma once

#include <algorithm>
#include <optional>
#include <string>
#include <string_view>

#include "mov/core/ascii.hpp"
#include "mov/core/provider/network_facts.hpp"
#include "mov/core/station.hpp"

namespace mov::core::provider {

/// The water levels of the regional associations of the U.S. Integrated Ocean
/// Observing System: a dataset id of its ERDDAP server, ^[a-z0-9_-]{1,32}$.
struct Ioos {
  static constexpr DataSource source = DataSource::ioos;
  static constexpr bool plain_gauge = true;
  static constexpr bool built = false;
  static constexpr NetworkFacts facts{
      .credit = "NOAA and the regional associations of IOOS",
      .licence = "Free to use and redistribute, not for legal use",
      .licence_url = "https://erddap.sensors.ioos.us/erddap/legal.html",
      .home_url = "https://sensors.ioos.us",
      .caution = std::nullopt};
  [[nodiscard]] static constexpr std::string canonical(std::string_view id) {
    return std::string{id};
  }
  [[nodiscard]] static constexpr bool valid_id(std::string_view id) noexcept {
    return not id.empty() and id.size() <= 32 and
           std::ranges::all_of(id, [](char c) {
             return ascii::is_digit(c) or (c >= 'a' and c <= 'z') or c == '_' or
                    c == '-';
           });
  }
};

}  // namespace mov::core::provider
