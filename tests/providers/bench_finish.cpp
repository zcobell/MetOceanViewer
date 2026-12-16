// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// Hidden benchmark ("[.][benchmark]"; run by name in a Release build): what
// the Network's thread spends on a large result. Two years of one-minute
// USGS values (1,051,200 samples in 22 pages) are fetched over the
// FakeTransport, then fetched again from the cache. Reported: the longest
// time the event loop did not turn during the fetch (the Finish step and
// the result's delivery are the large items), and what a cache hit costs
// the caller's thread and until its value is ready.

#include <QByteArray>
#include <QObject>
#include <QString>
#include <QTimer>
#include <QUrl>
#include <QUrlQuery>
#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <cstddef>
#include <format>
#include <iostream>
#include <optional>
#include <string>
#include <variant>
#include <vector>

#include "mov/core/provider/usgs.hpp"
#include "mov/core/timeseries.hpp"
#include "mov/providers/data_providers.hpp"
#include "mov/test/fixture.hpp"
#include "mov/test/providers/fake_transport.hpp"
#include "mov/test/providers/provider_test_support.hpp"
#include "mov/test/qt_drive.hpp"
#include "mov/test/scratch_dir.hpp"

namespace {

namespace cu = mov::core::usgs;
namespace core = mov::core;
using namespace mov::providers;
using namespace mov::test::providers;
using Clock = std::chrono::steady_clock;

constexpr std::size_t page_rows = 50'000;
constexpr std::size_t total_rows = 730 * 1440;

QByteArray page(std::size_t index) {
  const core::Time start = at(2024y / 1 / 1);
  const std::size_t first = index * page_rows;
  const std::size_t rows = std::min(page_rows, total_rows - first);
  std::string body = R"({"type":"FeatureCollection","features":[)";
  body.reserve(rows * 120);
  for (std::size_t i = 0; i < rows; ++i) {
    const auto t = std::chrono::floor<std::chrono::seconds>(
        start + std::chrono::minutes{static_cast<long long>(first + i)});
    body += std::format(
        R"({}{{"type":"Feature","properties":{{"time":"{:%Y-%m-%dT%H:%M:%S}+00:00","value":"{}","approval_status":"Approved","qualifier":null}},"id":"f{}","geometry":null}})",
        i == 0 ? "" : ",", t, (first + i) % 997, first + i);
  }
  body += std::format(R"(],"numberReturned":{},"links":[)", rows);
  if (first + rows < total_rows) {
    body += std::format(
        R"({{"rel":"next","href":"https://api.waterdata.usgs.gov/ogcapi/v1/collections/continuous/items?cursor=c{}&f=json"}})",
        index + 1);
  }
  return QByteArray::fromStdString(body + "]}");
}

/// The longest time between two turns of the event loop while it runs.
class StallProbe {
 public:
  StallProbe() {
    QObject::connect(&timer_, &QTimer::timeout, &timer_, [this] {
      const auto now = Clock::now();
      if (last_) {
        longest_ = std::max(longest_, now - *last_);
      }
      last_ = now;
    });
    timer_.start(0);
  }
  [[nodiscard]] std::chrono::microseconds longest() const {
    return std::chrono::duration_cast<std::chrono::microseconds>(longest_);
  }

 private:
  QTimer timer_;
  std::optional<Clock::time_point> last_;
  Clock::duration longest_{};
};

}  // namespace

TEST_CASE("benchmark: a two-year one-minute USGS result on the Network thread",
          "[.][benchmark]") {
  std::vector<QByteArray> pages;
  for (std::size_t i = 0; i * page_rows < total_rows; ++i) {
    pages.push_back(page(i));
  }
  const QByteArray series = QByteArray::fromStdString(mov::test::read_bytes(
      mov::test::fixture("io/usgs/series_by_parameter.json")));
  auto fake = fake_network([&](const HttpRequest& r) {
    if (r.url.path().contains(QStringLiteral("combined-metadata"))) {
      return FakeResponse{.what = FakeAnswer{.body = series}};
    }
    const QString cursor =
        QUrlQuery{r.url}.queryItemValue(QStringLiteral("cursor"));
    const std::size_t index =
        cursor.isEmpty() ? 0 : cursor.mid(1).toULongLong();
    return FakeResponse{.what = FakeAnswer{.body = pages.at(index)}};
  });
  UsgsProvider provider{*fake.network};
  const cu::Continuous request{
      .station = station<core::provider::Usgs>("USGS-01646500"),
      .series = cu::ByParameter{.parameter = *cu::ParameterCode::make("00060")},
      .range = span(at(2024y / 1 / 1), at(2025y / 12 / 31))};

  std::chrono::microseconds fetch_stall{};
  {
    const StallProbe probe;
    const auto r = finish(provider.fetch(request), std::chrono::minutes{10});
    REQUIRE(r);
    REQUIRE(*r);
    CHECK(std::get<core::TimeSeries>((*r)->value.data).size() == total_rows);
    fetch_stall = probe.longest();
  }

  const auto call_start = Clock::now();
  auto hit = provider.fetch(request);
  const auto call = Clock::now() - call_start;
  const auto ready = finish(std::move(hit));
  const auto until_ready = Clock::now() - call_start;
  REQUIRE(ready);
  REQUIRE(*ready);
  CHECK(fake.log->requests.size() == pages.size() + 1);

  using std::chrono::duration_cast;
  using std::chrono::microseconds;
  std::cout << std::format(
      "samples {}; longest event-loop stall during the fetch {} us; "
      "cache hit: fetch() call {} us, value ready after {} us\n",
      total_rows, fetch_stall.count(),
      duration_cast<microseconds>(call).count(),
      duration_cast<microseconds>(until_ready).count());
}
