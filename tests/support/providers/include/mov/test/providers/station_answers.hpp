// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

// Answers to the data providers' requests for a FakeTransport, from recorded
// cassettes and made-up values: what the app's selection-fetch and Details
// tests and the GUI's Details case serve.

#include <QByteArray>
#include <QString>
#include <QUrl>
#include <QUrlQuery>
#include <format>
#include <string>

#include "mov/test/fixture.hpp"
#include "mov/test/providers/fake_transport.hpp"
#include "mov/test/scratch_dir.hpp"

namespace mov::test::providers {

inline QByteArray bytes_of(const std::string& fixture) {
  return QByteArray::fromStdString(
      mov::test::read_bytes(mov::test::fixture(fixture)));
}

inline FakeResponse json(QByteArray body, int status = 200) {
  return FakeResponse{
      .what = FakeAnswer{.status = status, .body = std::move(body)}};
}

/// CO-OPS: three six-minute values from the request's first hour, as
/// observations (of the station asked) or as predictions.
inline FakeResponse coops_answer(const HttpRequest& r) {
  const QUrlQuery query{r.url};
  const QString begin =
      query.queryItemValue(QStringLiteral("begin_date"), QUrl::FullyDecoded);
  const std::string hour = (begin.left(4) + "-" + begin.mid(4, 2) + "-" +
                            begin.mid(6, 2) + begin.mid(8, 3))
                               .toStdString();
  const bool predictions = query.queryItemValue(QStringLiteral("product")) ==
                           QStringLiteral("predictions");
  const std::string station =
      query.queryItemValue(QStringLiteral("station")).toStdString();
  std::string body =
      predictions
          ? R"({"predictions":[)"
          : std::format(R"({{"metadata":{{"id":"{}"}},"data":[)", station);
  for (int i = 0; i < 3; ++i) {
    const std::string t = std::format("{}:{:02}", hour, 6 * i);
    body += std::format(R"({}{{"t":"{}","v":"0.{}"{}}})", i == 0 ? "" : ",", t,
                        i + 1,
                        predictions ? "" : R"(,"s":"0","f":"0,0,0,0","q":"v")");
  }
  return json(QByteArray::fromStdString(body + "]}"));
}

/// USGS: the site's recorded series, the gage height's metadata, three
/// values. `continuous` false: a site with only a daily series.
inline FakeResponse usgs_answer(const HttpRequest& r, bool continuous = true) {
  const QString url = r.url.toString();
  if (url.contains(QStringLiteral("data_type="))) {
    if (continuous) {
      return json(bytes_of("providers/cassettes/usgs_site_series/body1.json"));
    }
    return json(R"({"type":"FeatureCollection","features":[
{"type":"Feature","id":"2cf409b0d9694c01828f5d4ff14586a5","geometry":null,
 "properties":{"id":"2cf409b0d9694c01828f5d4ff14586a5","parameter_code":"00060",
  "parameter_name":"Discharge","statistic_id":"00003","primary":"Primary",
  "unit_of_measure":"ft^3/s","begin":"1930-03-01T05:00:00+00:00",
  "end":"2026-10-14T04:00:00+00:00","sublocation_identifier":null,
  "web_description":null}}],"numberReturned":1,"links":[]})");
  }
  if (url.contains(QStringLiteral("combined-metadata"))) {
    return json(R"({"type":"FeatureCollection","features":[
{"type":"Feature","id":"8a83eb3a3cbc4087b0c201cf07c0c76d","geometry":null,
 "properties":{"id":"8a83eb3a3cbc4087b0c201cf07c0c76d","parameter_code":"00065",
  "parameter_name":"Gage height","statistic_id":"00011","primary":"Primary",
  "unit_of_measure":"ft","begin":"2007-10-01T05:00:00+00:00",
  "end":"2026-10-15T09:50:00+00:00","sublocation_identifier":null,
  "web_description":null}}],"numberReturned":1,"links":[]})");
  }
  QByteArray body = R"({"type":"FeatureCollection","features":[)";
  for (int i = 0; i < 3; ++i) {
    body +=
        std::format(
            R"({}{{"type":"Feature","id":"v{}","geometry":null,"properties":{{"time":"2026-09-30T12:{:02}:00+00:00","value":"3.{}","approval_status":"Provisional","qualifier":null}}}})",
            i == 0 ? "" : ",", i, 15 * i, i)
            .c_str();
  }
  return json(body + R"(],"numberReturned":3,"links":[]})");
}

/// NDBC: the recorded September file and realtime2; any other file is
/// absent.
inline FakeResponse ndbc_answer(const HttpRequest& r) {
  const QString url = r.url.toString();
  const auto text = [](const std::string& fixture) {
    return FakeResponse{.what = FakeAnswer{.body = bytes_of(fixture),
                                           .content_type = "text/plain"}};
  };
  if (url.endsWith(QStringLiteral("realtime2/41002.txt"))) {
    return text("providers/cassettes/ndbc_latest_month/body3.txt");
  }
  if (url.endsWith(QStringLiteral("stdmet/Sep/41002.txt"))) {
    return text("providers/cassettes/ndbc_latest_month/body2.txt");
  }
  return FakeResponse{.what = FakeAnswer{.status = 404,
                                         .body = "Not Found",
                                         .content_type = "text/html"}};
}

inline bool is_coops(const HttpRequest& r) {
  return r.url.host() == QStringLiteral("api.tidesandcurrents.noaa.gov");
}
inline bool is_usgs(const HttpRequest& r) {
  return r.url.host() == QStringLiteral("api.waterdata.usgs.gov");
}

/// Every provider answered at once.
inline FakeResponse answer(const HttpRequest& r) {
  if (is_coops(r)) {
    return coops_answer(r);
  }
  if (is_usgs(r)) {
    return usgs_answer(r);
  }
  return ndbc_answer(r);
}

}  // namespace mov::test::providers
