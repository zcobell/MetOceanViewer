// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// What a large session costs (docs/phase6-design.md section 6.4): a run of 200
// stations for a year at six minutes. Hidden, and a measurement: it asserts no
// bound. Run it alone, in the release preset, with TMPDIR on the disk to
// measure:
//   build/release/tests/io/mov_io_session_tests "[session][benchmark]" -s

#include <algorithm>
#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <format>
#include <fstream>
#include <functional>
#include <memory>
#include <numbers>
#include <optional>
#include <ranges>
#include <span>
#include <string>
#include <string_view>

#include "json/session_decode.hpp"
#include "mov/core/quantity.hpp"
#include "mov/core/sample.hpp"
#include "mov/core/station_table.hpp"
#include "mov/core/time.hpp"
#include "mov/core/to_vector.hpp"
#include "mov/io/read_limits.hpp"
#include "mov/io/session.hpp"
#include "mov/test/scratch_dir.hpp"
#include "session_test_support.hpp"
#include "session_text.hpp"

namespace {

namespace core = mov::core;
namespace io = mov::io;
namespace lines = mov::io::detail::session;
namespace make = mov::test::session;

constexpr std::size_t stations = 200;
constexpr std::size_t times = std::size_t{365} * 240;

// A tide with a surge as a model writes them: a float made a double, whose
// shortest text has 17 digits.
core::StationTable year_of_a_run() {
  const auto level = [](std::size_t station, std::size_t t) {
    const double hours = static_cast<double>(t) / 10.0;
    const double phase = static_cast<double>(station) / 7.0;
    const double height =
        (0.6 * std::sin((2.0 * std::numbers::pi * hours / 12.42) + phase)) +
        (0.2 * std::sin((2.0 * std::numbers::pi * hours / 25.82) - phase)) +
        (0.1 * std::sin(hours * 0.37 * phase));
    return core::finite_or_missing(
        static_cast<double>(static_cast<float>(height)));
  };
  const auto indices = [](std::size_t n) {
    return std::views::iota(std::size_t{0}, n);
  };
  return core::StationTable::make(
             {core::Variable{
                 .meta = make::meta(core::Quantity::water_level, "", "m"),
                 .per_station = core::to_vector(
                     indices(stations) |
                     std::views::transform([&](std::size_t s) {
                       return core::to_vector(
                           indices(times) |
                           std::views::transform(
                               [&, s](std::size_t t) { return level(s, t); }));
                     }))}},
             {core::to_vector(
                 indices(times) | std::views::transform([](std::size_t t) {
                   return make::at(6 * static_cast<std::int64_t>(t));
                 }))},
             core::to_vector(
                 indices(stations) | std::views::transform([](std::size_t s) {
                   return core::StationRow{
                       .station =
                           make::file_station(std::format("s{}", s), "Station"),
                       .axis = 0};
                 })))
      .value();
}

template <class F>
auto timed(std::string& report, std::string_view what, F f) {
  const auto start = std::chrono::steady_clock::now();
  auto result = f();
  const std::chrono::duration<double> took =
      std::chrono::steady_clock::now() - start;
  report += std::format("{}: {:.2f} s\n", what, took.count());
  return result;
}

// The peak of the resident memory since the last reset (Linux), in MiB.
void reset_peak() { std::ofstream{"/proc/self/clear_refs"} << "5"; }
std::string peak() {
  std::ifstream status{"/proc/self/status"};
  std::string line;
  while (std::getline(status, line)) {
    if (line.starts_with("VmHWM:") or line.starts_with("VmRSS:")) {
      return line;
    }
  }
  return "unknown";
}

// Each line after the second made into values by `read`, and thrown away.
template <class Read>
std::size_t lines_read(std::string_view text, Read read) {
  lines::LineDecoder decoder;
  lines::MemoryBudget budget{io::session_limits::memory_bytes};
  return static_cast<std::size_t>(std::ranges::count_if(
      text | std::views::split('\n') | std::views::drop(2), [&](auto&& line) {
        return std::invoke(read, decoder, std::string_view{line}, budget,
                           io::ReadContext{})
            .has_value();
      }));
}

}  // namespace

TEST_CASE("a year of 200 stations, saved and opened",
          "[.][benchmark][session]") {
  const mov::test::ScratchDir dir;
  const auto path = dir / "year.movs";
  std::string report;

  auto session = std::make_unique<io::SessionFile>(make::smallest());
  session->work.layers = {make::station_layer("Year", year_of_a_run())};
  report += std::format("before saving {}\n", peak());
  reset_peak();
  REQUIRE(timed(report, "save", [&] {
            return io::write_session(path, *session);
          }).has_value());
  report += std::format("saving {}\n", peak());
  report += std::format("file: {} MB\n",
                        std::filesystem::file_size(path) / 1'000'000);
  // Without gzip and the disk: what the text alone costs.
  {
    const std::string text = timed(report, "save as text, in memory", [&] {
                               return io::format_session(*session);
                             }).value();
    report += std::format("text: {} MB\n", text.size() / 1'000'000);
    CHECK(timed(report, "open the text, in memory", [&] {
            return io::parse_session(std::as_bytes(std::span{text}), {});
          }).has_value());
    // The lines alone: by the JSON parser, and as they are read.
    timed(report, "every line by the JSON parser",
          [&] { return lines_read(text, &lines::LineDecoder::parsed); });
    timed(report, "every line as it is read",
          [&] { return lines_read(text, &lines::LineDecoder::other); });
  }
  const auto expected = *session;
  timed(report, "free a copy that is shared", [&] {
    session.reset();
    return 0;
  });

  reset_peak();
  auto read = std::optional{
      timed(report, "open", [&] { return io::read_session(path, {}); })};
  report += std::format("opening, with the old one there: {}\n", peak());
  REQUIRE(read->has_value());
  CHECK((*read)->value == expected);
  timed(report, "free what was read", [&] {
    read.reset();
    return 0;
  });
  WARN(report);
}
