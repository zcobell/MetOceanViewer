// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2027 Zach Cobell

// libFuzzer target: Kartverket's three readers. Laws:
//  - no crash, UB or hang;
//  - a listed gauge has a valid id, and each once;
//  - a table knows chart datum;
//  - a series of an answer is on chart datum, has a value and its times rise;
//  - a refusal's text error has a line inside the text.

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <functional>
#include <ranges>
#include <string>
#include <string_view>
#include <variant>

#include "mov/core/datum.hpp"
#include "mov/core/sample.hpp"
#include "mov/core/to_vector.hpp"
#include "mov/io/error.hpp"
#include "mov/io/wire/kartverket.hpp"

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data,
                                      std::size_t size);

namespace {

namespace core = mov::core;
namespace io = mov::io;
namespace wk = mov::io::wire::kartverket;

void require(bool holds) {
  if (not holds) {
    std::abort();
  }
}

/// The value of an accepted reply, or nullptr.
template <class T>
const T* value_of(const wk::Reply<T>& reply, std::string_view text) {
  if (not reply) {
    if (const auto* e = std::get_if<io::ParseError>(&reply.error())) {
      const auto lines =
          static_cast<std::size_t>(std::ranges::count(text, '\n')) + 1;
      require(e->line() >= 1 and e->line() <= lines);
    }
    return nullptr;
  }
  const auto* read = std::get_if<io::Read<T>>(&*reply);
  return read != nullptr ? &read->value : nullptr;
}

}  // namespace

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data,
                                      std::size_t size) {
  const std::string text(data, data + size);
  constexpr std::string_view type = "text/xml";

  const auto list = wk::read_station_list(text, type, {});
  if (const auto* gauges = value_of(list, text)) {
    auto ids = core::to_vector(
        *gauges | std::views::transform([](const auto& g) { return g.id; }));
    std::ranges::sort(ids);
    require(std::ranges::adjacent_find(ids) == ids.end());
  }

  static const wk::Station oslo = wk::Station::make("OSL").value();
  const auto levels = wk::read_levels(oslo, text, type, {});
  if (const auto* table = value_of(levels, text)) {
    require(table->knows(core::VerticalDatum::cd));
  }

  const auto values = wk::read_data(oslo, text, type, {});
  if (const auto* answer = value_of(values, text)) {
    for (const auto& [key, answered] : *answer) {
      const core::TimeSeries& series = answered.series;
      require(series.meta().datum() == core::VerticalDatum::cd);
      require(
          not std::ranges::all_of(series.samples(), &core::Sample::is_missing));
      require(std::ranges::adjacent_find(series.times(),
                                         std::ranges::greater_equal{}) ==
              series.times().end());
    }
  }
  return 0;
}
