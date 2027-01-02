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

/// The tide gauges of the Japan Meteorological Agency: ^[A-Z][A-Z0-9]$,
/// upper-cased.
struct JmaTides {
  static constexpr DataSource source = DataSource::jma_tides;
  static constexpr bool plain_gauge = true;
  static constexpr bool built = false;
  static constexpr NetworkFacts facts{
      .credit =
          "出典：気象庁ホームページ (Japan Meteorological Agency), processed "
          "by MetOceanViewer",
      .licence = "Public Data License 1.0",
      .licence_url = "https://www.jma.go.jp/jma/kishou/info/coment.html",
      .home_url = "https://www.data.jma.go.jp/kaiyou/db/tide/genbo/index.php",
      .caution = "Hourly and smoothed: short peaks are not in it"};
  [[nodiscard]] static constexpr std::string canonical(std::string_view id) {
    std::string out{id};
    std::ranges::transform(out, out.begin(), ascii::to_upper);
    return out;
  }
  [[nodiscard]] static constexpr bool valid_id(std::string_view id) noexcept {
    return id.size() == 2 and detail::is_upper(id[0]) and
           detail::is_upper_alnum(id[1]);
  }
};

}  // namespace mov::core::provider
