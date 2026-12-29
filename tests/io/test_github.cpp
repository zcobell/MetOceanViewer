// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The GitHub latest-release reader (docs/providers-design.md section 6.8),
// against the recorded body in tests/fixtures/io/github/.

#include <catch2/catch_test_macros.hpp>
#include <string>
#include <string_view>
#include <variant>

#include "mov/core/version.hpp"
#include "mov/io/error.hpp"
#include "mov/io/read_limits.hpp"
#include "mov/io/wire/github.hpp"
#include "mov/io/wire/origin.hpp"
#include "mov/test/fixture.hpp"
#include "mov/test/scratch_dir.hpp"

namespace {

namespace gh = mov::io::wire::github;
using mov::io::ParseErrc;

[[nodiscard]] ParseErrc parse_error(std::string_view body) {
  const auto r = gh::parse_latest_release(body, {});
  REQUIRE(not r);
  const auto* p = std::get_if<mov::io::ParseError>(&r.error());
  REQUIRE(p != nullptr);
  return p->code();
}

}  // namespace

TEST_CASE("the latest release is the project's releases/latest",
          "[io][github]") {
  const auto target = gh::latest_release_target();
  CHECK(target.origin == mov::io::wire::Origin::github);
  CHECK(target.path == "/repos/zcobell/MetOceanViewer/releases/latest");
  CHECK(target.query.empty());
}

TEST_CASE("a recorded latest release reads its tag, version, page and notes",
          "[io][github]") {
  const std::string body = mov::test::read_bytes(
      mov::test::fixture("io/github/latest_release.json"));
  const auto r = gh::parse_latest_release(body, {});
  REQUIRE(r);
  CHECK(r->value.tag == "v4.5.1");
  CHECK(r->value.version == mov::core::VersionNumber{.major_version = 4,
                                                     .minor_version = 5,
                                                     .patch_version = 1});
  CHECK(r->value.url ==
        "https://github.com/zcobell/MetOceanViewer/releases/tag/v4.5.1");
  CHECK(not r->value.notes.empty());
  CHECK(r->warnings.empty());
}

TEST_CASE("a release without notes has empty notes; a tag without v reads",
          "[io][github]") {
  const auto r = gh::parse_latest_release(
      R"({"tag_name":"5.0.0","html_url":"https://github.com/zcobell/MetOceanViewer/releases/tag/v1","body":null})",
      {});
  REQUIRE(r);
  CHECK(r->value.version.major_version == 5);
  CHECK(r->value.notes.empty());
  const auto upper = gh::parse_latest_release(
      R"({"tag_name":"V1.2.3","html_url":"https://github.com/zcobell/MetOceanViewer/releases/tag/v1"})",
      {});
  REQUIRE(upper);
  CHECK(upper->value.version.minor_version == 2);
}

TEST_CASE("a release tagged as a pre-release reads its version",
          "[io][github]") {
  const auto r = gh::parse_latest_release(
      R"({"tag_name":"v5.0.0-beta.1","html_url":"https://github.com/zcobell/MetOceanViewer/releases/tag/v5.0.0-beta.1"})",
      {});
  REQUIRE(r);
  CHECK(r->value.tag == "v5.0.0-beta.1");
  CHECK(r->value.version == mov::core::parse_version("5.0.0-beta.1"));
}

TEST_CASE("a latest-release body of the wrong shape is bad_member",
          "[io][github]") {
  CHECK(parse_error("[]") == ParseErrc::bad_member);
  CHECK(
      parse_error(
          R"({"html_url":"https://github.com/zcobell/MetOceanViewer/releases/tag/v1"})") ==
      ParseErrc::bad_member);
  CHECK(parse_error(R"({"tag_name":"v1.2.3"})") == ParseErrc::bad_member);
  CHECK(
      parse_error(
          R"({"tag_name":3,"html_url":"https://github.com/zcobell/MetOceanViewer/releases/tag/v1"})") ==
      ParseErrc::bad_member);
  CHECK(
      parse_error(
          R"({"tag_name":"latest","html_url":"https://github.com/zcobell/MetOceanViewer/releases/tag/v1"})") ==
      ParseErrc::bad_member);
  CHECK(parse_error(R"({"tag_name":"v1.2.3","html_url":1})") ==
        ParseErrc::bad_member);
  CHECK(
      parse_error(
          R"({"tag_name":"v1.2.3","html_url":"https://github.com/zcobell/MetOceanViewer/releases/tag/v1","body":2})") ==
      ParseErrc::bad_member);
  CHECK(
      parse_error(
          R"({"tag_name":"v1","tag_name":"v2","html_url":"https://github.com/zcobell/MetOceanViewer/releases/tag/v1"})") ==
      ParseErrc::bad_member);
  // The release page must be the project's: no other host, path
  // or scheme, and no look-alike prefix.
  for (const char* url :
       {"https://evil.example/zcobell/MetOceanViewer/releases/x",
        "http://github.com/zcobell/MetOceanViewer/releases/tag/v1",
        "https://github.com/zcobell/MetOceanViewerX/releases/tag/v1",
        "https://github.com/zcobell/MetOceanViewer/releases",
        "https://github.com.evil/zcobell/MetOceanViewer/releases/x"}) {
    CHECK(parse_error(std::string{R"({"tag_name":"v1.2.3","html_url":")"} +
                      url + "\"}") == ParseErrc::bad_member);
  }
  CHECK(parse_error("{") == ParseErrc::not_json);
  CHECK(parse_error("") == ParseErrc::empty_input);
}
