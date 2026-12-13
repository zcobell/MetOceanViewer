// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// Targets as URLs (docs/providers-design.md §4.1): composed requests are
// encoded one way only, so a recorded exchange matches; links are sent as
// the server wrote them.

#include <QString>
#include <QUrl>
#include <catch2/catch_test_macros.hpp>
#include <string>

#include "mov/io/wire/origin.hpp"
#include "mov/providers/url.hpp"

namespace wire = mov::io::wire;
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

TEST_CASE("a verbatim link is sent as written", "[providers][url]") {
  const std::string link =
      "https://api.waterdata.usgs.gov/ogcapi/v1/collections/continuous/"
      "items?cursor=Nj%3D&datetime=2026-10-01T00%3A00%3A00Z%2F2026&limit=2";
  const auto v = wire::Verbatim::make(
      wire::Origin::usgs, "/ogcapi/v1/collections/continuous/items", link);
  REQUIRE(v);
  CHECK(to_qurl(*v).toString(QUrl::FullyEncoded).toStdString() == link);
}
