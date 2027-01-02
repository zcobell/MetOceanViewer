// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2027 Zach Cobell

#include <catch2/catch_test_macros.hpp>
#include <set>
#include <string>
#include <string_view>

#include "mov/core/file_name.hpp"
#include "mov/core/provider/uk_ea.hpp"
#include "mov/core/station.hpp"

using mov::core::in_file_name;
using mov::core::max_id_in_file_name;

TEST_CASE("an id of letters, digits, _ and - is a file name as it is",
          "[core][file_name]") {
  for (const std::string_view id :
       {"8771450", "USGS-07374000", "42001", "ism-secoora_x"}) {
    CHECK(in_file_name(id) == id);
  }
}

TEST_CASE("any other byte is escaped, so names differ as ids do",
          "[core][file_name]") {
  CHECK(in_file_name("SU37/63") == "SU37~2F63");
  CHECK(in_file_name("E 1.2") == "E~201~2E2");
  CHECK(in_file_name("..") == "~2E~2E");
  CHECK(in_file_name("a~2Fb") == "a~7E2Fb");
  CHECK(in_file_name("ø") == "~C3~B8");
  CHECK(std::set{in_file_name("a/b"), in_file_name("a b"), in_file_name("a_b"),
                 in_file_name("a~2Fb")}
            .size() == 4);
}

TEST_CASE("a long id is cut and told from another by its hash",
          "[core][file_name]") {
  const std::string just_fits(max_id_in_file_name, 'x');
  CHECK(in_file_name(just_fits) == just_fits);

  const std::string one = just_fits + "1";
  const std::string other = just_fits + "2";
  const std::string name = in_file_name(one);
  CHECK(name.size() == max_id_in_file_name);
  CHECK(name.starts_with(std::string(87, 'x') + "~"));
  CHECK(name.find_first_not_of("0123456789ABCDEF", 88) == std::string::npos);
  CHECK(in_file_name(other) != name);
  CHECK(in_file_name(one) == name);

  // Long for its escapes alone.
  CHECK(in_file_name(std::string(33, '/')).size() == max_id_in_file_name);
}

TEST_CASE("a station's files begin with its network and its id",
          "[core][file_name]") {
  CHECK(mov::core::file_stem(
            mov::core::StationId<mov::core::provider::UkEa>::make("SU37/63")
                .value()) == "uk_ea-SU37~2F63");
  CHECK(mov::core::file_stem(
            mov::core::StationId<mov::core::provider::Coops>::make("8771450")
                .value()) == "noaa_coops-8771450");
}
