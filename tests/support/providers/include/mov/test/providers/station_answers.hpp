// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

// Answers to the data providers' requests for a FakeTransport, from recorded
// cassettes and made-up values: what the app's selection-fetch and Details
// tests and the GUI's Details case serve.

#include <QByteArray>
#include <QDateTime>
#include <QLatin1Char>
#include <QString>
#include <QStringList>
#include <QTimeZone>
#include <QUrl>
#include <QUrlQuery>
#include <algorithm>
#include <format>
#include <string>

#include "mov/core/time.hpp"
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

/// CO-OPS: three six-minute values from the request's first minute, as
/// observations (of the station asked) or as predictions. All but the first are
/// then inside the range asked for, at any time of the day: "the last day" of a
/// real clock begins at any minute and second.
inline FakeResponse coops_answer(const HttpRequest& r) {
  const QUrlQuery query{r.url};
  QDateTime begin = QDateTime::fromString(
      query.queryItemValue(QStringLiteral("begin_date"), QUrl::FullyDecoded),
      QStringLiteral("yyyyMMdd HH:mm"));
  begin.setTimeZone(QTimeZone::utc());
  const bool predictions = query.queryItemValue(QStringLiteral("product")) ==
                           QStringLiteral("predictions");
  const std::string station =
      query.queryItemValue(QStringLiteral("station")).toStdString();
  std::string body =
      predictions
          ? R"({"predictions":[)"
          : std::format(R"({{"metadata":{{"id":"{}"}},"data":[)", station);
  for (int i = 0; i < 3; ++i) {
    const std::string t = begin.addSecs(qint64{360} * i)
                              .toString(QStringLiteral("yyyy-MM-dd HH:mm"))
                              .toStdString();
    body += std::format(R"({}{{"t":"{}","v":"0.{}"{}}})", i == 0 ? "" : ",", t,
                        i + 1,
                        predictions ? "" : R"(,"s":"0","f":"0,0,0,0","q":"v")");
  }
  return json(QByteArray::fromStdString(body + "]}"));
}

/// CO-OPS as the API answers a range that reaches past `now`: hourly
/// predictions for the whole range, rising by 0.1, and the observations up to
/// `now`, or "no data" (HTTP 200) for a range after it.
inline FakeResponse coops_answer_until(const HttpRequest& r, core::Time now) {
  const QUrlQuery query{r.url};
  const auto time_of = [&query](const QString& name) {
    QDateTime t =
        QDateTime::fromString(query.queryItemValue(name, QUrl::FullyDecoded),
                              QStringLiteral("yyyyMMdd HH:mm"));
    t.setTimeZone(QTimeZone::utc());
    return t;
  };
  const bool predictions = query.queryItemValue(QStringLiteral("product")) ==
                           QStringLiteral("predictions");
  const QDateTime asked = time_of(QStringLiteral("end_date"));
  const QDateTime end =
      predictions ? asked
                  : std::min(asked, QDateTime::fromMSecsSinceEpoch(
                                        now.time_since_epoch().count(),
                                        QTimeZone::utc()));
  QStringList rows;
  for (QDateTime t = time_of(QStringLiteral("begin_date")); t <= end;
       t = t.addSecs(3600)) {
    rows.push_back(
        QStringLiteral(R"({"t":"%1","v":"%2"%3})")
            .arg(t.toString(QStringLiteral("yyyy-MM-dd HH:mm")))
            .arg(static_cast<double>(rows.size()) / 10.0)
            .arg(predictions
                     ? QString{}
                     : QStringLiteral(R"(,"s":"0","f":"0,0,0,0","q":"p")")));
  }
  if (rows.isEmpty()) {
    return json(bytes_of("io/coops/error_no_data.json"));
  }
  const QString body =
      predictions
          ? QStringLiteral(R"({"predictions":[%1]})")
          : QStringLiteral(R"({"metadata":{"id":"8729840"},"data":[%1]})");
  return json(body.arg(rows.join(QLatin1Char(','))).toUtf8());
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

/// The same, with the buoys 42001 to 42009 answered as the recorded one.
inline FakeResponse any_buoy(const HttpRequest& r) {
  if (is_coops(r) or is_usgs(r)) {
    return answer(r);
  }
  HttpRequest recorded = r;
  QString url = r.url.toString();
  for (int n = 1; n <= 9; ++n) {
    url.replace(QString::number(42000 + n), QStringLiteral("41002"));
  }
  recorded.url = QUrl{url};
  return ndbc_answer(recorded);
}

/// An answer that never comes, unless the test completes it.
inline FakeResponse hang(const HttpRequest& /*r*/) {
  return FakeResponse{.when = Hang{}};
}

}  // namespace mov::test::providers
