// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The series of a session read without the JSON parser
// (src/io/json/session_series.hpp): what it takes, and what it leaves.
// fuzz_session_series compares the two on any line.

#include <bit>
#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <cstddef>
#include <cstdint>
#include <format>
#include <limits>
#include <optional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

#include "json/session_decode.hpp"
#include "json/session_series.hpp"
#include "mov/core/cancelled.hpp"
#include "mov/core/sample.hpp"
#include "mov/core/to_vector.hpp"
#include "mov/io/read_limits.hpp"
#include "mov/io/session.hpp"
#include "mov/test/must.hpp"
#include "session_test_support.hpp"
#include "session_text.hpp"
#include "session_text_support.hpp"

namespace {

namespace core = mov::core;
namespace io = mov::io;
namespace lines = mov::io::detail::session;
namespace make = mov::test::session;
using lines::MemoryBudget;
using mov::test::must;

constexpr std::uint64_t plenty = 1'000'000;

std::optional<lines::DataLine> fast(std::string_view line) {
  MemoryBudget budget{plenty};
  return lines::series_as_written(line, budget, {}).value();
}
std::string line_of(std::string_view values) {
  return std::format(
      R"({{"series":{{"layer":0,"station":12,"column":3,"axis":4,"value":[{}]}}}})",
      values);
}
const std::vector<core::Sample>& samples_of(const lines::DataLine& line) {
  return std::get<lines::SeriesLine>(line.data).samples;
}

}  // namespace

TEST_CASE("a series as it is written is read without the parser",
          "[io][session]") {
  SECTION("of a layer") {
    const auto line = must(fast(line_of("0.25,null,-3,-0.0,0,1e+21")));
    CHECK(line.owner == lines::DataOwner{lines::ColumnOfLayer{
                            .layer = lines::LayerInFile{0},
                            .station = core::StationIndex{12},
                            .column = core::ColumnIndex{3}}});
    CHECK(std::get<lines::SeriesLine>(line.data).axis == 4);
    const auto& samples = samples_of(line);
    CHECK(samples == std::vector{core::finite_or_missing(0.25), core::Sample{},
                                 core::finite_or_missing(-3.0),
                                 core::finite_or_missing(0.0),
                                 core::finite_or_missing(0.0),
                                 core::finite_or_missing(1e21)});
    CHECK(std::bit_cast<std::uint64_t>(must(samples.at(3).value())) ==
          std::bit_cast<std::uint64_t>(-0.0));
  }
  SECTION("of an answer, some of it dry") {
    const auto line = must(fast(
        R"({"series":{"answer":7,"column":0,"axis":0,"value":[null,null,null,1],"dry":[[0,1],[2,1]]}})"));
    CHECK(line.owner == lines::DataOwner{lines::ColumnOfAnswer{
                            .answer = lines::AnswerInFile{7},
                            .column = core::ColumnIndex{0}}});
    CHECK(samples_of(line) ==
          std::vector{core::Sample{core::Dry{}}, core::Sample{},
                      core::Sample{core::Dry{}}, core::finite_or_missing(1.0)});
  }
  SECTION("of nothing") { CHECK(samples_of(must(fast(line_of("")))).empty()); }
}

TEST_CASE("the writer's series are read without the parser", "[io][session]") {
  const io::SessionFile session = make::full();
  const auto lines = make::lines_of(make::written(session));
  std::size_t series = 0;
  for (const std::string& line : lines) {
    if (not line.starts_with(R"({"series")")) {
      continue;
    }
    ++series;
    CAPTURE(line);
    // 5e-324 is left to the parser.
    CHECK(fast(line).has_value() == not line.contains("5e-324"));
  }
  CHECK(series == 15);
}

TEST_CASE("any other line is left to the parser", "[io][session]") {
  const std::string line = GENERATE(
      as<std::string>{}, "", "{}", R"({"series":{}})",
      // Numbers that JSON does not have, or that need care.
      line_of("+1"), line_of("01"), line_of(".5"), line_of("1."), line_of("1e"),
      line_of("0x1"), line_of("nan"), line_of("-"), line_of("-0"),
      line_of("0.0"), line_of("-0e5"), line_of("1e-400"), line_of("5e-324"),
      line_of("1e400"),
      // Values that are none, or not apart as they are written.
      line_of("true"), line_of("1,"), line_of(",1"), line_of("1,,2"),
      line_of("1, 2"), line_of("1 "), line_of("[1]"), line_of("nul"),
      // Around them.
      line_of("1") + " ", line_of("1") + "}", " " + line_of("1"),
      make::with(line_of("1"), R"("axis":4)", R"("axis":04)"),
      make::with(line_of("1"), R"("axis":4)", R"("axis":-4)"),
      make::with(line_of("1"), R"("axis":4)", R"("axis":4.0)"),
      make::with(line_of("1"), R"("axis":4)", R"("axis":4294967295)"),
      make::with(line_of("1"), R"("axis":4)", R"("axis":99999999999999999999)"),
      make::with(line_of("1"), R"("axis":4)", R"("axis":4,"axis":4)"),
      make::with(line_of("1"), R"([1])", R"([1],"later":1)"),
      make::with(line_of("1"), R"("layer":0,)", ""),
      // An owner's name without its number, and then the other owner.
      make::with(line_of("1"), R"("layer":0)", R"("answer":"layer":0)"),
      // Runs that are damage.
      make::with(line_of("null"), "[null]", R"([null],"dry":[])"),
      make::with(line_of("null"), "[null]", R"([null],"dry":[[0,2]])"),
      make::with(line_of("null"), "[null]", R"([null],"dry":[[1,1]])"),
      make::with(line_of("null"), "[null]", R"([null],"dry":[[0,0]])"),
      make::with(line_of("null"), "[null]", R"([null],"dry":[[0,1],[0,1]])"),
      make::with(line_of("1"), "[1]", R"([1],"dry":[[0,1]])"));
  CAPTURE(line);
  MemoryBudget budget{plenty};
  const auto read = lines::series_as_written(line, budget, {});
  REQUIRE(read.has_value());
  CHECK_FALSE(read->has_value());
  CHECK(budget == MemoryBudget{plenty});
}

TEST_CASE("a series takes its memory once, and only what there is",
          "[io][session]") {
  const std::string line = line_of("1,2,3");
  constexpr std::uint64_t needed =
      lines::series_bytes + (3 * lines::value_bytes);
  MemoryBudget enough{needed};
  CHECK(lines::series_as_written(line, enough, {}).value().has_value());
  CHECK(enough == MemoryBudget{0});
  MemoryBudget less{needed - 1};
  CHECK_FALSE(lines::series_as_written(line, less, {}).value().has_value());
  CHECK(less == MemoryBudget{needed - 1});
  // The line is damage then, with its column, as the parser says it.
  lines::LineDecoder decoder;
  const auto refused = decoder.other(line, less, {});
  REQUIRE_FALSE(refused.has_value());
  CHECK(must(make::damage_of(std::unexpected{refused.error()})).code ==
        io::ParseErrc::too_large);
}

TEST_CASE("a series asks whether to stop", "[io][session]") {
  MemoryBudget budget{plenty};
  const auto read = lines::series_as_written(
      line_of("1"), budget, io::StopToken{[] { return true; }});
  CHECK_FALSE(read.has_value());
}
