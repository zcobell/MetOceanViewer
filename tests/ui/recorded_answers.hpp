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
#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <cstddef>
#include <span>
#include <string>
#include <utility>
#include <variant>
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
  /// The recorded days with each station's last observation moved to
  /// `until_s` (seconds since 1970), or up to one step of its record before.
  explicit RecordedAnswers(qint64 until_s)
      : until_s_{until_s},
        // Parentheses: braces would make an array that holds the array.
        observed_(
            rows(recorded("chart/coops_8729840_observed.json.gz"), "data")),
        predicted_(rows(recorded("chart/coops_8729840_predicted.json.gz"),
                        "predictions")),
        river_(moved_river()),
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
      return river(QUrlQuery{r.url});
    }
    if (url.contains(QStringLiteral("combined-metadata"))) {
      return still_measured(providers::answer(r));
    }
    if (url.endsWith(QStringLiteral("realtime2/44025.txt"))) {
      return {.what = providers::FakeAnswer{.body = buoy_,
                                            .content_type = "text/plain"}};
    }
    return providers::answer(r);
  }

 private:
  static inline const QString minutes = QStringLiteral("yyyy-MM-dd HH:mm");
  static inline const QString usgs_seconds =
      QStringLiteral("yyyy-MM-ddTHH:mm:ss+00:00");

  /// How far to move a record of one value every `step_s` that ends at
  /// `last`: whole steps, so its times keep their minutes.
  [[nodiscard]] qint64 shift_of(const QDateTime& last, qint64 step_s) const {
    return (until_s_ - last.toSecsSinceEpoch()) / step_s * step_s;
  }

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
    const qint64 shift = shift_of(
        utc(observed_.last().toObject().value(QLatin1String{"t"}).toString(),
            minutes),
        360);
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
          utc(row.value(QLatin1String{"t"}).toString(), minutes).addSecs(shift);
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

  /// The river's values in the window asked for, `datetime=begin/end`: the
  /// provider refuses others.
  [[nodiscard]] providers::FakeResponse river(const QUrlQuery& query) const {
    const QStringList window =
        query.queryItemValue(QStringLiteral("datetime"), QUrl::FullyDecoded)
            .split(u'/');
    if (window.size() != 2) {
      FAIL_CHECK("no window: " << query.toString().toStdString());
      return {.what = mov::fetch::TransportErrc::other};
    }
    const QDateTime begin = QDateTime::fromString(window[0], Qt::ISODate);
    const QDateTime end = QDateTime::fromString(window[1], Qt::ISODate);
    QJsonArray out;
    for (const QJsonValue& row : river_) {
      const QDateTime at = QDateTime::fromString(
          row[QLatin1String{"properties"}][QLatin1String{"time"}].toString(),
          Qt::ISODate);
      if (at >= begin and at <= end) {
        out.push_back(row);
      }
    }
    return collection(out);
  }

  [[nodiscard]] static providers::FakeResponse collection(
      const QJsonArray& features) {
    const QJsonObject body{
        {QStringLiteral("type"), QStringLiteral("FeatureCollection")},
        {QStringLiteral("features"), features},
        {QStringLiteral("numberReturned"), features.size()},
        {QStringLiteral("links"), QJsonArray{}}};
    return providers::json(QJsonDocument{body}.toJson(QJsonDocument::Compact));
  }

  /// `features` with the time `name` of each one's properties replaced by
  /// `changed(time)`.
  template <typename F>
  [[nodiscard]] static QJsonArray retimed(QJsonArray features, const char* name,
                                          F changed) {
    for (QJsonValueRef value : features) {
      QJsonObject row = value.toObject();
      QJsonObject properties =
          row.value(QLatin1String{"properties"}).toObject();
      const QDateTime at = QDateTime::fromString(
          properties.value(QLatin1String{name}).toString(), Qt::ISODate);
      properties[QLatin1String{name}] =
          changed(at).toUTC().toString(usgs_seconds);
      row[QLatin1String{"properties"}] = properties;
      value = row;
    }
    return features;
  }

  [[nodiscard]] QJsonArray moved_river() const {
    const QJsonArray recorded_rows = rows(
        recorded("chart_view/usgs_01646500_gage_height.json.gz"), "features");
    const qint64 shift =
        shift_of(QDateTime::fromString(recorded_rows.last()
                                           .toObject()
                                           .value(QLatin1String{"properties"})
                                           .toObject()
                                           .value(QLatin1String{"time"})
                                           .toString(),
                                       Qt::ISODate),
                 300);
    return retimed(recorded_rows, "time",
                   [shift](const QDateTime& at) { return at.addSecs(shift); });
  }

  /// The site's recorded list of series, which ended in October 2026: what
  /// was measured then is measured until `until_s`. A series that ended
  /// earlier is not asked for data after its end.
  [[nodiscard]] providers::FakeResponse still_measured(
      providers::FakeResponse response) const {
    const auto* const answer =
        std::get_if<providers::FakeAnswer>(&response.what);
    if (answer == nullptr) {
      return response;
    }
    const QDateTime until =
        QDateTime::fromSecsSinceEpoch(until_s_, QTimeZone::utc());
    const QDateTime recorded_on =
        utc(QStringLiteral("2026-10-01 00:00"), minutes);
    return collection(retimed(rows(answer->body, "features"), "end",
                              [&](const QDateTime& end) {
                                return end >= recorded_on ? until : end;
                              }));
  }

  /// The buoy's file with its rows' times moved.
  [[nodiscard]] QByteArray moved_buoy() const {
    const QString stamp = QStringLiteral("yyyy MM dd HH mm");
    QStringList lines =
        QString::fromLatin1(recorded("chart_view/ndbc_44025_realtime2.txt.gz"))
            .split(u'\n', Qt::SkipEmptyParts);
    // Newest first, under two header lines.
    const auto newest = std::ranges::find_if(
        lines, [](const QString& line) { return not line.startsWith(u'#'); });
    REQUIRE(newest != lines.end());
    const qint64 shift = shift_of(utc(newest->first(stamp.size()), stamp), 600);
    for (QString& line : lines) {
      if (not line.startsWith(u'#')) {
        const QDateTime at =
            utc(line.first(stamp.size()), stamp).addSecs(shift);
        line = at.toString(stamp) + line.sliced(stamp.size());
      }
    }
    return (lines.join(u'\n') + u'\n').toLatin1();
  }

  qint64 until_s_;
  QJsonArray observed_;
  QJsonArray predicted_;
  QJsonArray river_;
  QByteArray buoy_;
};

}  // namespace mov::test::ui
