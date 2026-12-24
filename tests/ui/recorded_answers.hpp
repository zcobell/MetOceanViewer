// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

// The providers' answers for the chart's pictures: recorded days of a CO-OPS
// gauge, a USGS river and an NDBC buoy (tests/fixtures/ui/chart/,
// chart_view/), moved in time so that they end when the test wants. The
// application has the machine's clock, and its presets end at now.

#include <QByteArray>
#include <QDateTime>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonValue>
#include <QString>
#include <QStringList>
#include <QTimeZone>
#include <QUrl>
#include <QUrlQuery>
#include <catch2/catch_test_macros.hpp>
#include <cstddef>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include "mov/io/gzip.hpp"
#include "mov/test/fixture.hpp"
#include "mov/test/providers/fake_transport.hpp"
#include "mov/test/providers/station_answers.hpp"

namespace mov::test::ui {

/// A recorded answer, unzipped.
[[nodiscard]] inline QByteArray recorded(const std::string& fixture) {
  const std::string packed =
      mov::test::read_bytes(mov::test::fixture("ui/" + fixture));
  const auto unpacked =
      mov::io::gunzip(std::as_bytes(std::span{packed}), std::size_t{1} << 20U);
  REQUIRE(unpacked.has_value());
  return QByteArray::fromStdString(*unpacked);
}

class RecordedAnswers {
 public:
  /// The gauge's last observation.
  [[nodiscard]] static QDateTime observed_until() {
    return utc(QStringLiteral("2026-12-23 15:00"), minutes);
  }

  /// The recorded days `shift_s` seconds later.
  explicit RecordedAnswers(qint64 shift_s)
      : shift_s_{shift_s},
        // Parentheses: braces would make an array that holds the array.
        observed_(
            rows(recorded("chart/coops_8729840_observed.json.gz"), "data")),
        predicted_(rows(recorded("chart/coops_8729840_predicted.json.gz"),
                        "predictions")),
        river_(rows(recorded("chart_view/usgs_01646500_gage_height.json.gz"),
                    "features")),
        buoy_{moved_buoy()} {}

  [[nodiscard]] providers::FakeResponse operator()(
      const providers::HttpRequest& r) const {
    const QString url = r.url.toString();
    for (const char* const refused :
         {"mdapi", "monitoring-locations", "activestations", "github"}) {
      if (url.contains(QString::fromLatin1(refused))) {
        return {.what = mov::fetch::TransportErrc::host_not_found};
      }
    }
    if (providers::is_coops(r)) {
      return gauge(QUrlQuery{r.url});
    }
    if (url.contains(QStringLiteral("collections/continuous"))) {
      return river();
    }
    if (url.endsWith(QStringLiteral("realtime2/44025.txt"))) {
      return {.what = providers::FakeAnswer{.body = buoy_,
                                            .content_type = "text/plain"}};
    }
    return providers::answer(r);
  }

 private:
  static inline const QString minutes = QStringLiteral("yyyy-MM-dd HH:mm");

  [[nodiscard]] static QDateTime utc(const QString& text,
                                     const QString& format) {
    QDateTime t = QDateTime::fromString(text, format);
    t.setTimeZone(QTimeZone::utc());
    // Not REQUIRE: a transport is asked in an event handler, which Qt does
    // not let an exception through.
    if (not t.isValid()) {
      FAIL_CHECK("no time: " << text.toStdString());
    }
    return t;
  }

  [[nodiscard]] static QJsonArray rows(const QByteArray& body,
                                       const char* name) {
    const QJsonArray found = QJsonDocument::fromJson(body)
                                 .object()
                                 .value(QLatin1String{name})
                                 .toArray();
    REQUIRE_FALSE(found.isEmpty());
    return found;
  }

  [[nodiscard]] providers::FakeResponse gauge(const QUrlQuery& query) const {
    const auto bound = [&query](const char* name) {
      return utc(query.queryItemValue(QLatin1String{name}, QUrl::FullyDecoded),
                 QStringLiteral("yyyyMMdd HH:mm"));
    };
    const bool predictions = query.queryItemValue(QStringLiteral("product")) ==
                             QStringLiteral("predictions");
    const QDateTime begin = bound("begin_date");
    const QDateTime end = bound("end_date");
    QJsonArray out;
    for (const QJsonValue& value : predictions ? predicted_ : observed_) {
      QJsonObject row = value.toObject();
      const QDateTime at =
          utc(row.value(QLatin1String{"t"}).toString(), minutes)
              .addSecs(shift_s_);
      if (at >= begin and at <= end) {
        row[QLatin1String{"t"}] = at.toString(minutes);
        out.push_back(row);
      }
    }
    if (out.isEmpty()) {
      return providers::json(
          providers::bytes_of("io/coops/error_no_data.json"));
    }
    QJsonObject body;
    if (predictions) {
      body[QLatin1String{"predictions"}] = out;
    } else {
      body[QLatin1String{"metadata"}] =
          QJsonObject{{QStringLiteral("id"),
                       query.queryItemValue(QStringLiteral("station"))}};
      body[QLatin1String{"data"}] = out;
    }
    return providers::json(QJsonDocument{body}.toJson(QJsonDocument::Compact));
  }

  [[nodiscard]] providers::FakeResponse river() const {
    QJsonArray out;
    for (const QJsonValue& value : river_) {
      QJsonObject row = value.toObject();
      QJsonObject properties =
          row.value(QLatin1String{"properties"}).toObject();
      const QDateTime at =
          QDateTime::fromString(
              properties.value(QLatin1String{"time"}).toString(), Qt::ISODate)
              .addSecs(shift_s_);
      properties[QLatin1String{"time"}] =
          at.toUTC().toString(QStringLiteral("yyyy-MM-ddTHH:mm:ss+00:00"));
      row[QLatin1String{"properties"}] = properties;
      out.push_back(row);
    }
    const QJsonObject body{
        {QStringLiteral("type"), QStringLiteral("FeatureCollection")},
        {QStringLiteral("features"), out},
        {QStringLiteral("numberReturned"), out.size()},
        {QStringLiteral("links"), QJsonArray{}}};
    return providers::json(QJsonDocument{body}.toJson(QJsonDocument::Compact));
  }

  /// The buoy's file with its rows' times moved.
  [[nodiscard]] QByteArray moved_buoy() const {
    const QString stamp = QStringLiteral("yyyy MM dd HH mm");
    QStringList lines =
        QString::fromLatin1(recorded("chart_view/ndbc_44025_realtime2.txt.gz"))
            .split(u'\n', Qt::SkipEmptyParts);
    for (QString& line : lines) {
      if (not line.startsWith(u'#')) {
        // Whole ten minutes, the file's step.
        const QDateTime at =
            utc(line.first(stamp.size()), stamp).addSecs(shift_s_ / 600 * 600);
        line = at.toString(stamp) + line.sliced(stamp.size());
      }
    }
    return (lines.join(u'\n') + u'\n').toLatin1();
  }

  qint64 shift_s_;
  QJsonArray observed_;
  QJsonArray predicted_;
  QJsonArray river_;
  QByteArray buoy_;
};

}  // namespace mov::test::ui
