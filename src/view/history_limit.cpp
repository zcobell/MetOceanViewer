// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/view/history_limit.hpp"

#include <chrono>
#include <format>
#include <string>
#include <string_view>
#include <variant>

#include "mov/core/overloaded.hpp"

namespace mov::view {

std::string history_note(std::string_view network, const HistoryLimit& limit) {
  return std::visit(
      core::Overloaded{
          [](FullHistory) { return std::string{}; },
          [network](KeepsDays keeps) {
            return std::format("{} keeps {} days", network, keeps.days.count());
          },
          [network](BeginsOn begins) {
            const std::chrono::year_month_day day{begins.first};
            if (day.month() == std::chrono::January and
                day.day() == std::chrono::day{1}) {
              return std::format("{} data begin in {}", network,
                                 static_cast<int>(day.year()));
            }
            return std::format("{} data begin on {:%F}", network, day);
          }},
      limit);
}

}  // namespace mov::view
