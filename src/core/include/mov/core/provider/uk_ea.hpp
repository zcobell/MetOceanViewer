// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2027 Zach Cobell

#pragma once

#include <optional>
#include <string>
#include <string_view>

#include "mov/core/provider/network.hpp"
#include "mov/core/provider/network_facts.hpp"
#include "mov/core/station.hpp"

namespace mov::core::provider {

/// The Environment Agency, which covers England: at most 18 characters of a
/// plain gauge id. Some hold a space, a slash or a dot ("SU37/63").
struct UkEa {
  static constexpr DataSource source = DataSource::uk_ea;
  static constexpr bool plain_gauge = true;
  static constexpr bool built = false;
  static constexpr NetworkFacts facts{
      .credit =
          "This uses Environment Agency flood and river level data from the "
          "real-time data API (Beta)",
      .licence = "Open Government Licence v3.0",
      .licence_url =
          "https://www.nationalarchives.gov.uk/doc/"
          "open-government-licence/version/3/",
      .home_url =
          "https://environment.data.gov.uk/flood-monitoring/doc/reference",
      .caution = "Unchecked data"};
  [[nodiscard]] static constexpr std::string canonical(std::string_view id) {
    return std::string{id};
  }
  [[nodiscard]] static constexpr bool valid_id(std::string_view id) noexcept {
    return id.size() <= 18 and is_plain_gauge_id(id);
  }
};

}  // namespace mov::core::provider
