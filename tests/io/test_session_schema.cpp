// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The enums of docs/schemas/session-v1.schema.json marked "drift-tested", and
// its limits, against those of the reader and writer (tests may include
// nlohmann/json; src may not outside src/io/json/). That what is written
// validates is tools/check_json_schemas.py's to say, of the fixtures.

#include <catch2/catch_test_macros.hpp>
#include <filesystem>
#include <nlohmann/json.hpp>
#include <ranges>
#include <string>
#include <vector>

#include "mov/core/datum.hpp"
#include "mov/core/station.hpp"
#include "mov/core/to_vector.hpp"
#include "mov/io/session.hpp"
#include "mov/test/scratch_dir.hpp"
#include "session_text.hpp"

namespace {

namespace core = mov::core;
namespace limits = mov::io::session_limits;

const nlohmann::json& schema() {
  static const nlohmann::json loaded = nlohmann::json::parse(
      mov::test::read_bytes(std::filesystem::path{MOV_TEST_REPO_DIR} / "docs" /
                            "schemas" / "session-v1.schema.json"));
  return loaded;
}

const nlohmann::json& at(const std::string& pointer) {
  return schema().at(nlohmann::json::json_pointer{"/$defs/" + pointer});
}

}  // namespace

TEST_CASE("the session schema's enums are the reader's tokens",
          "[io][session][schema]") {
  CHECK(at("datum/enum").get<std::vector<std::string>>() ==
        core::to_vector(core::Enumerators<core::VerticalDatum>::values |
                        std::views::transform([](core::VerticalDatum d) {
                          return std::string{core::to_string(d)};
                        })));
  CHECK(at("stations/properties/line/enum").get<std::vector<std::string>>() ==
        core::to_vector(mov::io::detail::session::line_tokens |
                        std::views::transform([](const auto& row) {
                          return std::string{row.token};
                        })));
  // Every source, in order.
  const auto sources = std::views::iota(
      0U, static_cast<unsigned>(core::DataSource::sa_water) + 1U);
  CHECK(at("station/properties/network/enum").get<std::vector<std::string>>() ==
        core::to_vector(sources | std::views::transform([](unsigned source) {
                          return std::string{core::to_token(
                              static_cast<core::DataSource>(source))};
                        })));
}

TEST_CASE("the session schema's limits are the reader's",
          "[io][session][schema]") {
  CHECK(at("text/maxLength") == limits::string_bytes);
  CHECK(at("time/maximum") == core::max_abs_time_ms);
  CHECK(at("work/properties/layers/maxItems") == limits::layers);
  CHECK(at("work/properties/types/maxProperties") == limits::shown_types);
  CHECK(at("work/properties/pairing/properties/manual/maxItems") ==
        limits::manual_pairs);
  CHECK(at("work/properties/pairing/properties/against_tide/maxItems") ==
        limits::layers);
  CHECK(at("stations/properties/columns/maxItems") == limits::columns);
  CHECK(at("stations/properties/station/maxItems") == limits::stations);
  CHECK(at("answer_line/properties/answer/properties/columns/maxItems") ==
        limits::columns);
  CHECK(at("answer_line/properties/answer/properties/site/maxItems") ==
        limits::site_series);
  CHECK(at("axis_line/properties/axis/maxItems") == limits::axis_runs);
  CHECK(at("values/maxItems") == limits::values);
  CHECK(at("dry/minItems") == 1);
  CHECK(at("dry/maxItems") == limits::values);
  CHECK(at("header_line/properties/answers/maximum") == limits::answers);
  CHECK(at("marks_line/properties/marks/properties/mark/maxItems") ==
        limits::marks);
}
