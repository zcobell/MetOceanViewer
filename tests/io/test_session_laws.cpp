// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The two laws of mov/io/session.hpp, on sessions that are made up: what
// check_session takes is read back as it was, and what is read can be written.

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>
#include <cstddef>
#include <cstdint>
#include <format>
#include <ranges>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "mov/core/joined.hpp"
#include "mov/core/overloaded.hpp"
#include "mov/core/quantity.hpp"
#include "mov/core/shared.hpp"
#include "mov/core/station_table.hpp"
#include "mov/core/time.hpp"
#include "mov/core/timeseries.hpp"
#include "mov/core/to_vector.hpp"
#include "mov/io/session.hpp"
#include "session_maker.hpp"
#include "session_test_support.hpp"
#include "session_text.hpp"
#include "session_text_support.hpp"

namespace {

namespace core = mov::core;
namespace io = mov::io;
namespace make = mov::test::session;
using io::SessionFile;

using mov::test::made::Maker;

}  // namespace

TEST_CASE("what can be written is read back as it was", "[io][session]") {
  constexpr std::uint64_t sessions = 2000;
  std::size_t taken = 0;
  for (const std::uint64_t seed :
       std::views::iota(std::uint64_t{0}, sessions)) {
    const SessionFile session = Maker{seed}.session();
    const auto checked = io::check_session(session);
    const auto text = io::format_session(session);
    CAPTURE(seed);
    REQUIRE(text.has_value() == checked.has_value());
    if (not text) {
      REQUIRE(text.error() == checked.error());
      continue;
    }
    ++taken;
    const auto read = make::parse(*text);
    REQUIRE(read.has_value());
    REQUIRE(read->warnings.empty());
    REQUIRE(read->value == session);
    REQUIRE(io::format_session(read->value) == *text);
  }
  // Both happen: a law of nothing would hold too.
  CAPTURE(taken);
  CHECK(taken > sessions / 5);
  CHECK(taken < sessions);
}

TEST_CASE("the shares of the layers and answers are the session's",
          "[io][session]") {
  constexpr std::uint64_t sessions = 200;
  for (const std::uint64_t seed :
       std::views::iota(std::uint64_t{0}, sessions)) {
    SessionFile session = Maker{seed}.session();
    CAPTURE(seed);
    if (not io::check_session(session)) {
      continue;
    }
    SessionFile bare = session;
    bare.work = {};
    bare.view = {.camera = session.view.camera};
    std::uint64_t header = io::detail::session::header_line_size(bare);
    for (const io::SessionLayer& layer : session.work.layers) {
      const auto share = io::session_share(layer);
      REQUIRE(share.has_value());
      CHECK(share->memory ==
            std::visit(mov::core::Overloaded{
                           [](const io::SessionStations& stations) {
                             return io::session_load(*stations.table);
                           },
                           [](const io::SessionMarks& marks) {
                             return io::session_load(*marks.marks);
                           }},
                       layer.data));
      header += share->header;
    }
    session.work = {.layers = std::move(session.work.layers)};
    session.view = bare.view;
    // Layers have a comma between them, and each share has one.
    CHECK(io::detail::session::header_line_size(session) ==
          header - (session.work.layers.empty() ? 0 : 1));
  }
}

TEST_CASE("an answer without room is left out, and the session is written",
          "[io][session]") {
  SessionFile session = make::full();
  const std::vector<io::SessionAnswer> all = session.answers;
  REQUIRE(all.size() == 3);
  SECTION("none, while all have room") {
    CHECK(io::take_answers_without_room(session).empty());
    CHECK(session.answers == all);
  }
  SECTION("one that no session can hold") {
    const auto too_long =
        make::text(std::string(io::session_limits::string_bytes + 1, 'n'));
    session.answers.at(1).name = too_long;
    REQUIRE_FALSE(io::check_session(session).has_value());
    const auto left = io::take_answers_without_room(session);
    REQUIRE(left.size() == 1);
    CHECK(left.front().name == too_long);
    CHECK(session.answers == std::vector{all.at(0), all.at(2)});
    CHECK(io::check_session(session).has_value());
  }
  SECTION("one more than a session has") {
    session.answers.assign(io::session_limits::answers + 1, all.at(2));
    CHECK(io::take_answers_without_room(session).size() == 1);
    CHECK(session.answers.size() == io::session_limits::answers);
    CHECK(io::check_session(session).has_value());
  }
}

TEST_CASE("the answers that come first have the room", "[io][session]") {
  // Of 2^22 values each: 64 MiB, and as much again for the times, twice.
  constexpr std::size_t values = io::session_limits::values;
  const core::TimeAxis times =
      core::to_vector(std::views::iota(std::size_t{0}, values) |
                      std::views::transform([](std::size_t i) {
                        return make::at(static_cast<std::int64_t>(i));
                      }));
  const core::Shared<core::TimeSeries> series{
      core::TimeSeries::make(times, core::Column(values),
                             make::meta(core::Quantity::water_level))
          .value()};
  const std::uint64_t each = io::session_load(*series);
  const std::size_t fit = io::session_limits::memory_bytes / each;
  SessionFile session = make::smallest();
  io::SessionAnswer answer = make::full().answers.at(2);
  answer.series = {{.role = io::AnswerRole::observed, .series = series}};
  session.answers.assign(fit + 2, answer);
  session.answers.back().series.clear();
  session.answers.back().name = make::text("small");
  const auto left = io::take_answers_without_room(session);
  // The small one behind them has room yet.
  CHECK(left.size() == 1);
  CHECK(session.answers.size() == fit + 1);
  CHECK(session.answers.back().name == make::text("small"));
  CHECK(io::check_session(session).has_value());
}

TEST_CASE("a session is measured as it is written", "[io][session]") {
  const SessionFile session = make::full();
  const auto lines = make::lines_of(make::written(session));
  namespace words = io::detail::session;
  CHECK(words::header_line_size(session) == lines.at(1).size() + 1);
  for (const std::size_t a :
       std::views::iota(std::size_t{0}, session.answers.size())) {
    CHECK(words::answer_line_size(session.answers.at(a)) ==
          lines.at(2 + a).size() + 1);
  }
}

namespace {

// A layer of `count` stations, each with this name.
SessionFile with_stations(std::size_t count, const std::string& name) {
  const auto rows =
      core::to_vector(std::views::iota(std::size_t{0}, count) |
                      std::views::transform([&name](std::size_t i) {
                        return core::StationRow{.station = make::file_station(
                                                    std::format("{}", i), name),
                                                .axis = 0};
                      }));
  SessionFile session = make::smallest();
  session.work.layers = {make::station_layer(
      "names",
      core::StationTable::make(
          {core::Variable{.meta = make::meta(core::Quantity::water_level),
                          .per_station = std::vector<core::Column>(count)}},
          {{}}, rows)
          .value())};
  return session;
}

}  // namespace

// Line 2 has no other limit than its own.
TEST_CASE("check_session measures line 2", "[io][session]") {
  const auto checked = io::check_session(
      with_stations(5000, std::string(io::session_limits::string_bytes, 'n')));
  REQUIRE_FALSE(checked.has_value());
  CHECK(checked.error().code == io::FormatErrc::over_limit);
  CHECK(checked.error().subject == "header line");
}

TEST_CASE("what could not be written again is not read", "[io][session]") {
  constexpr std::size_t stations = 5000;
  constexpr std::size_t limit = io::session_limits::header_line_bytes;
  constexpr std::string_view row = R"("name":"n","lon":-90.25,"lat":29.5})";
  auto lines = make::lines_of(make::written(with_stations(stations, "n")));
  // Line 2 as long as it may be, but for less than a byte a station. 1e-5 is as
  // long as 29.5, and is written "1e-05". Made from a short one, and read once:
  // 16 MiB take a debug build seconds.
  std::string& header = lines.at(1);
  const std::string name((limit - header.size()) / stations, 'n');
  header = core::joined(
      header | std::views::split(row) | std::views::transform([](auto part) {
        return std::string_view{part};
      }),
      R"("name":"n)" + name + R"(","lon":-90.25,"lat":1e-5})");
  REQUIRE(header.size() < limit);
  REQUIRE(header.size() + stations > limit);
  CHECK(make::refusal_of(make::parse(make::joined(lines))) ==
        io::FormatErrc::over_limit);
}
