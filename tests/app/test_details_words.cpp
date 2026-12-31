// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The Details panel's words when it has no data (mov/app/details_words.hpp):
// a sentence a user would say, naming the provider, with the technical
// account apart in `details`.

#include <QString>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <optional>
#include <string>
#include <vector>

#include "mov/app/details_words.hpp"
#include "mov/app/message.hpp"
#include "mov/app/station_fetch.hpp"
#include "mov/core/cancelled.hpp"
#include "mov/core/provider/query.hpp"
#include "mov/core/time.hpp"
#include "mov/core/units.hpp"
#include "mov/fetch/describe.hpp"
#include "mov/fetch/error.hpp"
#include "mov/fetch/policy.hpp"
#include "mov/fetch/steps.hpp"
#include "mov/io/wire/origin.hpp"
#include "mov/view/coops_menus.hpp"
#include "mov/view/pairing.hpp"
#include "mov/view/query_state.hpp"

namespace {

namespace fetch = mov::fetch;
namespace view = mov::view;
using mov::app::failure_words;
using mov::app::Message;

const QString coops = QStringLiteral("NOAA CO-OPS");

fetch::Failure failure(fetch::Error error) {
  using namespace std::chrono;
  const auto begin = mov::core::Time{sys_days{2026y / December / 18}};
  return fetch::Failure{
      .error = std::move(error),
      .unit = fetch::UnitLabel{fetch::Window{
          .range = *mov::core::TimeRange::make(begin, begin + days{30})}}};
}

constexpr auto origin = mov::io::wire::Origin::coops_data;

}  // namespace

TEST_CASE("a failure reads as the user would say it, with a next step",
          "[app][details][words]") {
  struct Row {
    fetch::Error error;
    QString title;
    QString body;
  };
  const std::vector<Row> rows{
      {.error =
           fetch::TransportError{.code = fetch::TransportErrc::host_not_found,
                                 .origin = origin},
       .title = QStringLiteral("Couldn't reach NOAA CO-OPS."),
       .body = QStringLiteral("Check your internet connection.")},
      {.error =
           fetch::TransportError{
               .code = fetch::TransportErrc::connection_refused,
               .origin = origin},
       .title = QStringLiteral("Couldn't reach NOAA CO-OPS."),
       .body = QStringLiteral("Check your internet connection.")},
      {.error =
           fetch::TransportError{
               .code = fetch::TransportErrc::inactivity_timeout,
               .origin = origin},
       .title = QStringLiteral("NOAA CO-OPS didn't answer in time."),
       .body = QStringLiteral("Try again in a moment.")},
      {.error = fetch::TransportError{.code = fetch::TransportErrc::tls,
                                      .origin = origin},
       .title = QStringLiteral("Couldn't connect securely to NOAA CO-OPS."),
       .body = QStringLiteral(
           "Check your network and your computer's date and time.")},
      {.error = fetch::TransportError{.code = fetch::TransportErrc::other,
                                      .origin = origin},
       .title = QStringLiteral("Something went wrong talking to NOAA CO-OPS."),
       .body = QStringLiteral("Try again later.")},
      {.error = fetch::HttpError{.status = 503, .origin = origin},
       .title = QStringLiteral("NOAA CO-OPS is having trouble right now."),
       .body = QStringLiteral("Try again later.")},
      {.error = fetch::HttpError{.status = 404, .origin = origin},
       .title = QStringLiteral("NOAA CO-OPS couldn't find this data."),
       .body = QString{}},
      {.error = fetch::HttpError{.status = 403, .origin = origin},
       .title = QStringLiteral("NOAA CO-OPS turned the request down."),
       .body = QStringLiteral("Try again later.")},
      {.error = fetch::RateLimited{.origin = origin, .retry_after = {}},
       .title = QStringLiteral(
           "NOAA CO-OPS is busy and asked the app to slow down."),
       .body = QStringLiteral("Try again in a few minutes.")},
      {.error = fetch::NoData{},
       .title = QStringLiteral("NOAA CO-OPS has no data for this time range."),
       .body =
           QStringLiteral("Choose another range in the Range field above.")},
      {.error = fetch::DeadlineExceeded{},
       .title = QStringLiteral("NOAA CO-OPS took too long to send the data."),
       .body = QStringLiteral("Try a shorter time range.")},
      {.error = fetch::OutOfMemory{},
       .title = QStringLiteral("The data are too large to load."),
       .body = QStringLiteral("Try a shorter time range.")},
      {.error = mov::core::Cancelled{},
       .title = QStringLiteral("The download was stopped."),
       .body = QString{}},
      {.error = fetch::TaskFailed{},
       .title =
           QStringLiteral("Something went wrong downloading from NOAA CO-OPS."),
       .body = QStringLiteral(
           "Try again. If it keeps happening, please report it.")},
  };
  for (const Row& row : rows) {
    const fetch::Failure f = failure(row.error);
    const Message m = failure_words(f, coops, view::Published::at_once);
    INFO(fetch::describe(f));
    CHECK(m.title == row.title);
    CHECK(m.body == row.body);
    // The account, with the window and the reason, is kept for Details.
    CHECK(m.details == QString::fromStdString(fetch::describe(f)));
    CHECK(m.details.contains(QStringLiteral("2026-12-18")));
  }
}

TEST_CASE("a service that asked for a pause: the words say how long",
          "[app][details][words]") {
  using std::chrono::seconds;
  const auto body = [](seconds pause) {
    const Message m = failure_words(
        failure(fetch::RateLimited{.origin = origin, .retry_after = pause}),
        coops, view::Published::at_once);
    // The service's own number is in the account.
    CHECK(m.details.contains(QString::number(pause.count())));
    return m.body.toStdString();
  };
  CHECK(body(seconds{5}) == "Try again in a minute.");
  CHECK(body(seconds{61}) == "Try again in 2 minutes.");
  CHECK(body(seconds{1200}) == "Try again in 20 minutes.");
  CHECK(body(seconds{3540}) == "Try again in 59 minutes.");
  CHECK(body(seconds{3541}) == "Try again in an hour.");
  // Whatever it asked for, the app asks again after an hour.
  CHECK(body(seconds{86400}) == "Try again in an hour.");
  CHECK(body(seconds{2147483648}) == "Try again in an hour.");
}

TEST_CASE("no hourly observations: they are published once verified",
          "[app][details][words]") {
  const QString why = QStringLiteral(
      "NOAA publishes hourly water levels only once they are verified, some "
      "weeks later.");
  const auto words = [](fetch::Error error) {
    return failure_words(failure(std::move(error)), coops,
                         view::Published::once_verified);
  };
  CHECK(words(fetch::NoData{}).title == why);
  CHECK(words(fetch::NoData{}).body ==
        QStringLiteral("Choose an earlier range in the Range field above."));
  // Any other failure is its own.
  CHECK(words(fetch::OutOfMemory{}).title ==
        QStringLiteral("The data are too large to load."));
}

TEST_CASE("a stall, a query not offered and an unlisted station",
          "[app][details][words]") {
  const Message stalled = mov::app::stalled_words(QStringLiteral("NDBC"));
  CHECK(stalled.title == QStringLiteral("NDBC stopped sending data."));
  CHECK(stalled.details.isEmpty());

  const Message product =
      mov::app::not_offered_words(mov::core::coops::NotOffered::product, coops);
  CHECK(product.title ==
        QStringLiteral("This station doesn't measure that product."));
  CHECK(product.body ==
        QStringLiteral("Choose another parameter above; NOAA CO-OPS has "
                       "nothing to send for this one."));
  CHECK(mov::app::not_offered_words(mov::core::coops::NotOffered::datum, coops)
            .body == QStringLiteral("Choose another datum above; NOAA CO-OPS "
                                    "has nothing to send for this one."));
  const Message site = mov::app::not_offered_words(
      mov::core::usgs::NotOffered::parameter, QStringLiteral("USGS"));
  CHECK(site.title ==
        QStringLiteral("This site doesn't measure that parameter."));
  CHECK(site.body == QStringLiteral("Choose another parameter above; USGS has "
                                    "nothing to send for this one."));
  CHECK(
      mov::app::not_offered_words(mov::core::RangeOutOfBounds{}, coops).title ==
      QStringLiteral("That time range is too far out."));

  using mov::view::UnlistedReason;
  CHECK(mov::app::unlisted_words(UnlistedReason::no_catalog).title ==
        QStringLiteral("The NOAA CO-OPS station list is still loading."));
  CHECK(mov::app::unlisted_words(UnlistedReason::not_in_catalog).title ==
        QStringLiteral("NOAA CO-OPS doesn't list this station."));
  CHECK(mov::app::unlisted_words(UnlistedReason::offers_nothing).title ==
        QStringLiteral("NOAA CO-OPS offers no data for this station."));
}

TEST_CASE("why a run has no gauge beside it", "[app][details]") {
  using view::WhyGone;
  const QString gauge = QStringLiteral("Pensacola");
  CHECK(mov::app::waiting_for_lists_words() ==
        QStringLiteral("Waiting for the station lists."));
  CHECK(mov::app::fetching_gauge_words(gauge, QStringLiteral("NOAA CO-OPS")) ==
        QStringLiteral("Fetching Pensacola from NOAA CO-OPS."));
  CHECK(mov::app::no_gauge_near_words(
            mov::core::Length::in(100.0, mov::core::LengthUnit::meter)) ==
        QStringLiteral("No gauge within 100 m to compare with."));
  CHECK(mov::app::gauge_without_words(gauge) ==
        QStringLiteral("Pensacola has no data for the run's time."));
  CHECK(mov::app::gauge_failed_words(gauge, QStringLiteral("Why.")) ==
        QStringLiteral("Pensacola: Why."));
  for (const WhyGone why : {WhyGone::layer_removed, WhyGone::used_as_run,
                            WhyGone::no_catalog, WhyGone::not_in_catalog}) {
    CHECK(mov::app::pair_gone_words(why).contains(
        QStringLiteral("the gauge you chose"), Qt::CaseInsensitive));
  }
}

TEST_CASE("the words of a fetch's progress", "[app][details]") {
  using mov::app::FetchProgress;
  using mov::app::FetchStep;
  using mov::app::FetchWait;
  using mov::app::progress_words;
  constexpr mov::fetch::Units one_of_three{.done = 1, .total = 3};
  constexpr FetchStep second{.number = 2, .count = 2};
  CHECK(progress_words({}) == QStringLiteral("Starting"));
  CHECK(progress_words({.step = {}, .units = mov::fetch::Units{}}) ==
        QStringLiteral("Starting"));
  CHECK(progress_words({.step = {}, .units = one_of_three}) ==
        QStringLiteral("1 of 3 requests"));
  CHECK(progress_words({.step = second, .units = std::nullopt}) ==
        QStringLiteral("Step 2 of 2"));
  CHECK(progress_words({.step = second, .units = one_of_three}) ==
        QString::fromUtf8("Step 2 of 2 \u00b7 1 of 3 requests"));
  // A wait is what it does now, whatever it has done.
  CHECK(progress_words(
            {.step = {}, .units = one_of_three, .wait = FetchWait::others}) ==
        QStringLiteral("Waiting for other requests"));
  CHECK(
      progress_words(
          {.step = second, .units = std::nullopt, .wait = FetchWait::server}) ==
      QString::fromUtf8("Step 2 of 2 \u00b7 Waiting: the service asked for "
                        "a pause"));
}
