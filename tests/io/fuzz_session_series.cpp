// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// Fuzzes the reader of a session's `series` lines that does without the JSON
// parser (src/io/json/session_series.hpp) against the parser. Laws:
//  - a line that it takes, the parser takes, with the same owner, axis, samples
//    (bit for bit) and memory;
//  - from a line that it does not take, it takes no memory.
//
// The first byte says what the rest is: a line, or the values of one.

#include <algorithm>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <string>
#include <variant>
#include <vector>

#include "json/session_decode.hpp"
#include "json/session_series.hpp"
#include "mov/core/sample.hpp"
#include "mov/io/read_limits.hpp"
#include "session_text.hpp"

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data,
                                      std::size_t size);

namespace {

namespace core = mov::core;
namespace lines = mov::io::detail::session;

[[noreturn]] void fail() { std::abort(); }

constexpr std::uint64_t memory = std::uint64_t{1} << 20;

bool is_same(const core::Sample& a, const core::Sample& b) {
  const auto x = a.value();
  const auto y = b.value();
  return x and y ? std::bit_cast<std::uint64_t>(*x) ==
                       std::bit_cast<std::uint64_t>(*y)
                 : a == b;
}

}  // namespace

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data,
                                      std::size_t size) {
  if (size == 0) {
    return 0;
  }
  const std::string rest(data + 1, data + size);
  const std::string line =
      data[0] % 2 == 0
          ? rest
          : R"({"series":{"layer":0,"station":0,"column":0,"axis":0,"value":[)" +
                rest + "]}}";
  lines::MemoryBudget budget{memory};
  const auto taken = lines::series_as_written(line, budget, {});
  if (not taken) {
    fail();  // nobody has said stop
  }
  if (not *taken) {
    if (budget != lines::MemoryBudget{memory}) {
      fail();
    }
    return 0;
  }
  lines::MemoryBudget parser_budget{memory};
  lines::LineDecoder decoder;
  const auto parsed = decoder.parsed(line, parser_budget, {});
  const auto* const other =
      parsed ? std::get_if<lines::DataLine>(&*parsed) : nullptr;
  if (other == nullptr or other->owner != (*taken)->owner or
      budget != parser_budget) {
    fail();
  }
  const auto& mine = std::get<lines::SeriesLine>((*taken)->data);
  const auto& theirs = std::get<lines::SeriesLine>(other->data);
  if (mine.axis != theirs.axis or
      not std::ranges::equal(mine.samples, theirs.samples, is_same)) {
    fail();
  }
  return 0;
}
