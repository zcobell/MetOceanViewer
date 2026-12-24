// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

// The providers' answers for the chart's pictures: recorded days of a CO-OPS
// gauge, a USGS river and an NDBC buoy (tests/fixtures/ui/chart/,
// chart_view/). They are served as recorded, only cut to the window asked for,
// so the application's clock has to stand on those days
// (AppServicesOptions::clock_start): gauge_time or buoy_time.

#include <QByteArray>
#include <QDateTime>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonValue>
#include <QLatin1String>
#include <QString>
#include <QStringList>
#include <QUrl>
#include <QUrlQuery>
#include <algorithm>
#include <array>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <cstddef>
#include <iterator>
#include <span>
#include <string>

#include "mov/core/time.hpp"
#include "mov/io/gzip.hpp"
#include "mov/test/fixture.hpp"
#include "mov/test/providers/fake_transport.hpp"
#include "mov/test/providers/station_answers.hpp"

namespace mov::test::ui {

/// The last observation of the gauge, and the newest row of the buoy's file,
/// after the river's last value.
inline constexpr core::Time gauge_time{
    std::chrono::sys_days{std::chrono::year{2026} / 12 / 23} +
    std::chrono::hours{15}};
inline constexpr core::Time buoy_time{
    std::chrono::sys_days{std::chrono::year{2026} / 12 / 24} +
    std::chrono::minutes{820}};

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
  [[nodiscard]] providers::FakeResponse operator()(
      const providers::HttpRequest& r) const {
    const QString url = r.url.toString();
    const QUrlQuery query{r.url};
    if (providers::is_coops(r)) {
      return gauge(query);
    }
    if (url.contains(QStringLiteral("collections/continuous"))) {
      return river(query);
    }
    if (url.contains(QStringLiteral("combined-metadata"))) {
      return river_series(query);
    }
    if (url.endsWith(QStringLiteral("realtime2/44025.txt"))) {
      return {.what = providers::FakeAnswer{.body = buoy_,
                                            .content_type = "text/plain"}};
    }
    return providers::answer(r);
  }

 private:
  [[nodiscard]] static QJsonArray rows(const QByteArray& body,
                                       const char* name) {
    const QJsonArray found = QJsonDocument::fromJson(body)
                                 .object()
                                 .value(QLatin1String{name})
                                 .toArray();
    REQUIRE_FALSE(found.isEmpty());
    return found;
  }

  template <typename Keep>
  [[nodiscard]] static QJsonArray kept(const QJsonArray& rows, Keep keep) {
    QJsonArray out;
    std::ranges::copy_if(rows, std::back_inserter(out), keep);
    return out;
  }

  [[nodiscard]] static providers::FakeResponse body(const QJsonObject& object) {
    return providers::json(
        QJsonDocument{object}.toJson(QJsonDocument::Compact));
  }

  /// CO-OPS writes times so that they sort as text: "yyyyMMdd HH:mm" in a
  /// request, "yyyy-MM-dd HH:mm" in an answer.
  [[nodiscard]] providers::FakeResponse gauge(const QUrlQuery& query) const {
    const auto bound = [&query](const char* name) {
      const QString asked =
          query.queryItemValue(QLatin1String{name}, QUrl::FullyDecoded);
      return asked.first(4) + u'-' + asked.sliced(4, 2) + u'-' +
             asked.sliced(6);
    };
    const QString begin = bound("begin_date");
    const QString end = bound("end_date");
    const bool predictions = query.queryItemValue(QStringLiteral("product")) ==
                             QStringLiteral("predictions");
    const QJsonArray found =
        kept(predictions ? predicted_ : observed_, [&](const QJsonValue& row) {
          const QString at = row[QLatin1String{"t"}].toString();
          return at >= begin and at <= end;
        });
    if (found.isEmpty()) {
      return providers::json(
          providers::bytes_of("io/coops/error_no_data.json"));
    }
    if (predictions) {
      return body({{QStringLiteral("predictions"), found}});
    }
    return body(
        {{QStringLiteral("metadata"),
          QJsonObject{{QStringLiteral("id"),
                       query.queryItemValue(QStringLiteral("station"))}}},
         {QStringLiteral("data"), found}});
  }

  /// The river's values in the window asked for, `datetime=begin/end`: the
  /// provider refuses others.
  [[nodiscard]] providers::FakeResponse river(const QUrlQuery& query) const {
    const QStringList window =
        query.queryItemValue(QStringLiteral("datetime"), QUrl::FullyDecoded)
            .split(u'/');
    // Not REQUIRE: a transport is asked in an event handler, which Qt does
    // not let an exception through.
    if (window.size() != 2) {
      FAIL_CHECK("no window: " << query.toString().toStdString());
      return {.what = mov::fetch::TransportErrc::other};
    }
    const QDateTime begin = QDateTime::fromString(window[0], Qt::ISODate);
    const QDateTime end = QDateTime::fromString(window[1], Qt::ISODate);
    return collection(kept(river_, [&](const QJsonValue& row) {
      const QDateTime at =
          QDateTime::fromString(property(row, "time"), Qt::ISODate);
      return at >= begin and at <= end;
    }));
  }

  /// The site's series: all, or those of the parameter and the statistic asked
  /// for.
  [[nodiscard]] providers::FakeResponse river_series(
      const QUrlQuery& query) const {
    return collection(kept(series_, [&query](const QJsonValue& row) {
      return std::ranges::all_of(
          std::array{"parameter_code", "statistic_id"},
          [&](const char* const name) {
            const QString asked = query.queryItemValue(QLatin1String{name});
            return asked.isEmpty() or asked == property(row, name);
          });
    }));
  }

  [[nodiscard]] static QString property(const QJsonValue& feature,
                                        const char* name) {
    return feature[QLatin1String{"properties"}][QLatin1String{name}].toString();
  }

  [[nodiscard]] static providers::FakeResponse collection(
      const QJsonArray& features) {
    return body({{QStringLiteral("type"), QStringLiteral("FeatureCollection")},
                 {QStringLiteral("features"), features},
                 {QStringLiteral("numberReturned"), features.size()},
                 {QStringLiteral("links"), QJsonArray{}}});
  }

  QJsonArray observed_ =
      rows(recorded("chart/coops_8729840_observed.json.gz"), "data");
  QJsonArray predicted_ =
      rows(recorded("chart/coops_8729840_predicted.json.gz"), "predictions");
  QJsonArray river_ = rows(
      recorded("chart_view/usgs_01646500_gage_height.json.gz"), "features");
  QJsonArray series_ =
      rows(recorded("chart_view/usgs_01646500_series.json.gz"), "features");
  QByteArray buoy_ = recorded("chart_view/ndbc_44025_realtime2.txt.gz");
};

}  // namespace mov::test::ui
