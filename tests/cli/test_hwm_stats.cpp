// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// metocean-data hwm-stats, run in-process: MetOceanHWMStats's report, its
// numbers checked against the reference statistics of golden.py
// (tests/fixtures/core/hwm/golden.txt, exact rational arithmetic), and its
// failures.

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <cmath>
#include <cstddef>
#include <nlohmann/json.hpp>
#include <string>
#include <string_view>
#include <vector>

#include "../core/hwm_fixture.hpp"
#include "cli_harness.hpp"
#include "mov/test/fixture.hpp"
#include "mov/test/scratch_dir.hpp"

namespace {

using mov::test::arg;
using mov::test::CliHarness;
using mov::test::CliResult;
using mov::test::fixture;

bool contains(std::string_view text, std::string_view part) {
  return text.find(part) != std::string_view::npos;
}

CliResult run(const std::vector<std::string>& args) {
  return CliHarness{}.run(args);
}

std::string hwm(std::string_view name) {
  return arg(fixture("core/hwm/" + std::string{name}));
}

// Relative 1e-12, or absolute 1e-12 near zero (as tests/io/test_hwm_golden).
bool agrees(double a, double b) {
  return std::abs(a - b) <= 1e-12 * std::max(std::abs(a), std::abs(b)) or
         std::abs(a - b) <= 1e-12;
}

constexpr double metres_per_foot = 0.3048;

}  // namespace

TEST_CASE("hwm-stats: the report, as MetOceanHWMStats laid it out",
          "[cli][hwm-stats]") {
  const CliResult r = run({"hwm-stats", hwm("hwm_basic.csv"), "--units", "m"});
  CHECK(r.code == 0);
  CHECK(r.err.empty());
  CHECK(r.out ==
        "Processed 8 high water marks. [Ignored 2 dry locations]\n"
        "Regression Line Slope:     1.214286\n"
        "Regression Line Intercept: -0.333333 m\n"
        "Correlation (R2):          0.875935\n"
        "Mean Error:                0.416667 m\n"
        "Standard Deviation:        0.944281 m\n"
        "\n"
        "Error Classes (modeled - observed, m):\n"
        "  [-inf, -1.5)            0\n"
        "  [-1.5, -1)              0\n"
        "  [-1, -0.5)              1\n"
        "  [-0.5, 0)               1\n"
        "  [0, 0.5)                1\n"
        "  [0.5, 1)                2\n"
        "  [1, 1.5)                0\n"
        "  [1.5, inf)              1\n"
        "  dry                     2\n");
}

TEST_CASE("hwm-stats: through the origin, and what has no value",
          "[cli][hwm-stats]") {
  const CliResult origin = run({"hwm-stats", hwm("hwm_one_wet.csv"), "--units",
                                "m", "--through-origin"});
  CHECK(origin.code == 0);
  CHECK(contains(origin.out,
                 "Regression Line Intercept: 0 (through the origin)\n"));
  // One wet mark: no R2 and no standard deviation.
  CHECK(contains(origin.out, "Correlation (R2):          n/a\n"));
  CHECK(contains(origin.out, "Standard Deviation:        n/a\n"));
}

TEST_CASE("hwm-stats: the JSON report agrees with golden.py",
          "[cli][hwm-stats]") {
  struct Case {
    std::string name;
    mov::core::LengthUnit unit;
  };
  const Case c = GENERATE(
      Case{.name = "hwm_basic.csv", .unit = mov::core::LengthUnit::meter},
      Case{.name = "hwm_ft.csv", .unit = mov::core::LengthUnit::foot},
      Case{.name = "hwm_ties.csv", .unit = mov::core::LengthUnit::meter});
  const bool feet = c.unit == mov::core::LengthUnit::foot;
  // golden.txt holds lengths in metres; the report gives them in --units.
  const double per_unit = feet ? metres_per_foot : 1.0;
  const mov::test::Golden golden{c.name};
  for (const std::string_view mode : {"free", "origin"}) {
    CAPTURE(c.name, mode);
    std::vector<std::string> args{"hwm-stats",       hwm(c.name), "--units",
                                  feet ? "ft" : "m", "--format",  "json"};
    if (mode == "origin") {
      args.emplace_back("--through-origin");
    }
    const CliResult r = run(args);
    REQUIRE(r.code == 0);
    const auto json = nlohmann::json::parse(r.out);
    const std::string prefix{mode};
    CHECK(json.at("format").get<std::string>() == "metoceanviewer-hwm-stats");
    CHECK(json.at("unit").get<std::string>() == (feet ? "ft" : "m"));
    CHECK(json.at("marks").get<std::size_t>() == golden.count("total"));
    CHECK(json.at("wet").get<std::size_t>() == golden.count("wet"));
    CHECK(agrees(json.at("slope").get<double>(),
                 golden.number(prefix + ".slope")));
    CHECK(agrees(json.at("mean_error").get<double>() * per_unit,
                 golden.number("mean_error")));
    CHECK(agrees(json.at("error_stddev").get<double>() * per_unit,
                 golden.number("error_stddev")));
    CHECK(agrees(json.at("r_squared").get<double>(),
                 golden.number(prefix + ".r2")));
    if (mode == "free") {
      CHECK(agrees(json.at("intercept").get<double>() * per_unit,
                   golden.number("free.intercept")));
    } else {
      CHECK(json.at("intercept").is_null());
    }
    // The classes: golden.txt lists each mark's category (0 dry, then 1 to
    // 8 for the bins).
    std::vector<std::size_t> counts(9, 0);
    for (const std::string& code : golden.words("categories")) {
      ++counts[std::stoul(code)];
    }
    CHECK(json.at("classes").at("dry").get<std::size_t>() == counts[0]);
    CHECK(json.at("classes").at("counts").get<std::vector<std::size_t>>() ==
          std::vector<std::size_t>(counts.begin() + 1, counts.end()));
  }
}

TEST_CASE("hwm-stats: breaks of one's own, in --units", "[cli][hwm-stats]") {
  const CliResult r = run({"hwm-stats", hwm("hwm_basic.csv"), "--units", "m",
                           "--breaks", "-3,-2,-1,0,1,2,3", "--format", "json"});
  CHECK(r.code == 0);
  const auto json = nlohmann::json::parse(r.out);
  CHECK(json.at("classes").at("breaks").get<std::vector<double>>() ==
        std::vector<double>{-3, -2, -1, 0, 1, 2, 3});
  // Errors -0.25 ... 2.0: three in [0, 1), two in [-1, 0), one in [2, 3).
  CHECK(json.at("classes").at("counts").get<std::vector<std::size_t>>() ==
        std::vector<std::size_t>{0, 0, 0, 2, 3, 0, 1, 0});
}

TEST_CASE("hwm-stats: what ends without statistics", "[cli][hwm-stats]") {
  const CliResult dry =
      run({"hwm-stats", hwm("hwm_allDry.csv"), "--units", "m"});
  CHECK(dry.code == 3);
  CHECK(dry.out.empty());
  CHECK(contains(dry.err, "all 3 marks are dry: no statistics"));

  const CliResult one =
      run({"hwm-stats", hwm("hwm_one_wet.csv"), "--units", "m"});
  CHECK(one.code == 1);
  CHECK(one.out.empty());
  CHECK(contains(one.err, "(try --through-origin)"));

  const CliResult missing =
      run({"hwm-stats", "no/such/marks.csv", "--units", "m"});
  CHECK(missing.code == 1);
  CHECK(contains(missing.err, "cannot open 'no/such/marks.csv'"));

  const CliResult bad =
      run({"hwm-stats", arg(fixture("io/hwm/hwm_out_of_range.csv")), "--units",
           "m"});
  CHECK(bad.code == 1);
  CHECK(contains(bad.err, "line "));
}

TEST_CASE("hwm-stats: the reader's warnings, and an interrupt",
          "[cli][hwm-stats]") {
  const CliResult header =
      run({"hwm-stats", arg(fixture("io/hwm/hwm_header.csv")), "--units", "m"});
  CHECK(header.code == 0);
  CHECK(contains(header.err, "metocean-data: warning: "));
  CHECK(contains(header.err, "a header line was skipped"));

  const CliResult interrupted = CliHarness{}.interrupted().run(
      {"hwm-stats", hwm("hwm_basic.csv"), "--units", "m"});
  CHECK(interrupted.code == 130);
  CHECK(interrupted.out.empty());
}
