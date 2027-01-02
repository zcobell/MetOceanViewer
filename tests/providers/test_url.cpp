// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// Targets as URLs (docs/providers-design.md §4.1): composed requests are
// encoded one way only, so a recorded exchange matches; links are sent as
// the server wrote them.

#include <QString>
#include <QUrl>
#include <catch2/catch_test_macros.hpp>
#include <ranges>
#include <string>
#include <utility>
#include <vector>

#include "mov/core/to_vector.hpp"
#include "mov/io/wire/origin.hpp"
#include "mov/providers/url.hpp"
#include "mov/test/must.hpp"

namespace wire = mov::io::wire;
using mov::providers::to_form_body;
using mov::providers::to_qurl;

TEST_CASE("a composed request encodes its parameters in order",
          "[providers][url]") {
  const wire::Composed c{
      .origin = wire::Origin::coops_data,
      .path = "/api/prod/datagetter",
      .query = {{.name = "product", .value = "water_level"},
                {.name = "begin_date", .value = "20261001 00:00"},
                {.name = "properties", .value = "time,value"},
                {.name = "datetime", .value = "a/b"},
                {.name = "odd", .value = "1+1&x=#?"}}};
  const QUrl url = to_qurl(c);
  CHECK(url.isValid());
  CHECK(url.toString(QUrl::FullyEncoded) ==
        QStringLiteral("https://api.tidesandcurrents.noaa.gov/api/prod/"
                       "datagetter?product=water_level&begin_date=20261001%"
                       "2000:00&properties=time,value&datetime=a/b&odd=1%"
                       "2B1%26x%3D%23%3F"));
}

TEST_CASE("a path segment is one name, whatever it holds", "[providers][url]") {
  const auto url = [](const std::vector<std::string>& names) {
    auto segments = mov::core::to_vector(
        names | std::views::transform([](const std::string& name) {
          return mov::test::must(wire::PathSegment::make(name));
        }));
    return to_qurl(
               wire::Composed{.origin = wire::Origin::ndbc,
                              .path = "/id/stations",
                              .segments = std::move(segments),
                              .query = {{.name = "site", .value = "a/b c"}}})
        .toEncoded()
        .toStdString();
  };
  const std::string start = "https://www.ndbc.noaa.gov/id/stations";
  const std::string end = "?site=a/b%20c";
  CHECK(url({}) == start + end);
  CHECK(url({"41002", "readings"}) == start + "/41002/readings" + end);
  CHECK(url({"SU37/63"}) == start + "/SU37%2F63" + end);
  CHECK(url({"Hutt River at Taita Gorge"}) ==
        start + "/Hutt%20River%20at%20Taita%20Gorge" + end);
  // Nothing in a name ends the path, or is taken for an escape.
  CHECK(url({"a+b?c#d%2Fe&f=g;h:i,j@k"}) ==
        start + "/a%2Bb%3Fc%23d%252Fe%26f%3Dg%3Bh%3Ai%2Cj%40k" + end);
  CHECK(url({"Wh\xC4\x81ngai"}) == start + "/Wh%C4%81ngai" + end);
  // Dots written as escapes are three characters each, and no step up.
  CHECK(url({"%2E", "%2e%2E"}) == start + "/%252E/%252e%252E" + end);
  CHECK(url({"...", ".a"}) == start + "/.../.a" + end);
}

TEST_CASE("bytes that are not UTF-8 are sent as they are", "[providers][url]") {
  const QUrl url = to_qurl(wire::Composed{
      .origin = wire::Origin::ndbc,
      .path = "/p\xFF",
      .segments = {mov::test::must(wire::PathSegment::make("Troms\xF8"))},
      .query = {{.name = "site", .value = "\xC3"}}});
  CHECK(url.toEncoded().toStdString() ==
        "https://www.ndbc.noaa.gov/p%FF/Troms%F8?site=%C3");
}

TEST_CASE("a verbatim link is sent as written", "[providers][url]") {
  const std::string link =
      "https://api.waterdata.usgs.gov/ogcapi/v1/collections/continuous/"
      "items?cursor=Nj%3D&datetime=2026-10-01T00%3A00%3A00Z%2F2026&limit=2";
  const auto v = wire::Verbatim::make(
      wire::Origin::usgs, "/ogcapi/v1/collections/continuous/items", link);
  REQUIRE(v);
  CHECK(to_qurl(*v).toString(QUrl::FullyEncoded).toStdString() == link);
}

TEST_CASE("a form's names and values are escaped", "[providers][url]") {
  CHECK(to_form_body({{.name = "a b", .value = "1+1=2&3"},
                      {.name = "ort", .value = "K\xC3\xB6ln/Rhein"}})
            .toStdString() == "a%20b=1%2B1%3D2%263&ort=K%C3%B6ln%2FRhein");
  CHECK(to_form_body({}).isEmpty());
}
