// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/details_words.hpp"

#include <QLocale>
#include <QString>
#include <algorithm>
#include <chrono>
#include <optional>
#include <utility>
#include <variant>

#include "mov/app/message.hpp"
#include "mov/app/station_fetch.hpp"
#include "mov/app/to_qstring.hpp"
#include "mov/core/cancelled.hpp"
#include "mov/core/datum.hpp"
#include "mov/core/overloaded.hpp"
#include "mov/core/provider/coops.hpp"
#include "mov/core/provider/gauge.hpp"
#include "mov/core/provider/query.hpp"
#include "mov/core/units.hpp"
#include "mov/fetch/describe.hpp"
#include "mov/fetch/error.hpp"
#include "mov/fetch/gate.hpp"
#include "mov/fetch/policy.hpp"
#include "mov/io/error.hpp"
#include "mov/view/coops_menus.hpp"
#include "mov/view/menu_rows.hpp"
#include "mov/view/pairing.hpp"
#include "mov/view/query_state.hpp"

namespace mov::app {

namespace {

/// What the user reads first and what they can do, without the account.
struct Words {
  QString said;
  QString next;
};

[[nodiscard]] Words transport_words(fetch::TransportErrc code,
                                    const QString& p) {
  using enum fetch::TransportErrc;
  switch (code) {
    case host_not_found:
    case connection_refused:
      return {.said = QStringLiteral("Couldn't reach %1.").arg(p),
              .next = QStringLiteral("Check your internet connection.")};
    case inactivity_timeout:
    case too_slow:
      return {.said = QStringLiteral("%1 didn't answer in time.").arg(p),
              .next = QStringLiteral("Try again in a moment.")};
    case connection_closed:
      return {.said = QStringLiteral("The connection to %1 dropped.").arg(p),
              .next = QStringLiteral("Try again.")};
    case tls:
      return {.said = QStringLiteral("Couldn't connect securely to %1.").arg(p),
              .next = QStringLiteral(
                  "Check your network and your computer's date and time.")};
    case redirect_refused:
    case body_too_large:
    case other:
      break;
  }
  return {.said = QStringLiteral("Something went wrong talking to %1.").arg(p),
          .next = QStringLiteral("Try again later.")};
}

[[nodiscard]] Words http_words(int status, const QString& p) {
  constexpr int server_errors = 500;
  constexpr int not_found = 404;
  if (status >= server_errors) {
    return {.said = QStringLiteral("%1 is having trouble right now.").arg(p),
            .next = QStringLiteral("Try again later.")};
  }
  if (status == not_found) {
    return {.said = QStringLiteral("%1 couldn't find this data.").arg(p),
            .next = {}};
  }
  return {.said = QStringLiteral("%1 turned the request down.").arg(p),
          .next = QStringLiteral("Try again later.")};
}

/// When the service may be asked again: after `pause`, as it said, but an hour
/// at most, after which the app asks again whatever it said
/// (fetch::longest_host_pause).
[[nodiscard]] QString try_again_in(std::optional<std::chrono::seconds> pause) {
  using std::chrono::minutes;
  if (not pause) {
    return QStringLiteral("Try again in a few minutes.");
  }
  const minutes left = std::chrono::ceil<minutes>(
      std::min<std::chrono::milliseconds>(*pause, fetch::longest_host_pause));
  if (left <= minutes{1}) {
    return QStringLiteral("Try again in a minute.");
  }
  if (left >= std::chrono::hours{1}) {
    return QStringLiteral("Try again in an hour.");
  }
  return QStringLiteral("Try again in %1 minutes.").arg(left.count());
}

[[nodiscard]] Words range_words(const QString& p) {
  return {
      .said = QStringLiteral("%1 can't send data for this time range.").arg(p),
      .next = QStringLiteral("Choose another range in the Range field above.")};
}

[[nodiscard]] Words error_words(const fetch::Error& error, const QString& p) {
  const auto fault = [&p] {
    return Words{
        .said =
            QStringLiteral("Something went wrong downloading from %1.").arg(p),
        .next = QStringLiteral("Try again. If it keeps happening, please "
                               "report it.")};
  };
  const auto unreadable = [&p] {
    return Words{
        .said = QStringLiteral("%1 sent data the app couldn't read.").arg(p),
        .next = QStringLiteral("Try again later.")};
  };
  return std::visit(
      core::Overloaded{
          [&](const fetch::TransportError& e) {
            return transport_words(e.code, p);
          },
          [&](const fetch::HttpError& e) { return http_words(e.status, p); },
          [&](const fetch::RateLimited& e) {
            return Words{
                .said = QStringLiteral("%1 is busy and asked the app to slow "
                                       "down.")
                            .arg(p),
                .next = try_again_in(e.retry_after)};
          },
          [&](const fetch::ServiceError&) {
            return Words{
                .said = QStringLiteral("%1 couldn't provide this data.").arg(p),
                .next = QStringLiteral(
                    "Try another parameter or range in the fields above.")};
          },
          [&](const fetch::NoData&) {
            return Words{
                .said = QStringLiteral("%1 has no data for this time range.")
                            .arg(p),
                .next = QStringLiteral(
                    "Choose another range in the Range field above.")};
          },
          [&](const fetch::DeadlineExceeded&) {
            return Words{
                .said =
                    QStringLiteral("%1 took too long to send the data.").arg(p),
                .next = QStringLiteral("Try a shorter time range.")};
          },
          [&](const fetch::Unalignable&) { return range_words(p); },
          [&](const fetch::UnsupportedRange&) { return range_words(p); },
          [&](const fetch::OutOfMemory&) {
            return Words{
                .said = QStringLiteral("The data are too large to load."),
                .next = QStringLiteral("Try a shorter time range.")};
          },
          [&](const core::Cancelled&) {
            return Words{.said = QStringLiteral("The download was stopped."),
                         .next = {}};
          },
          [&](const io::FileError&) { return unreadable(); },
          [&](const io::ParseError&) { return unreadable(); },
          [&](const io::NcError&) { return unreadable(); },
          [&](const io::FormatError&) { return unreadable(); },
          [&](const fetch::UnitMismatch&) { return unreadable(); },
          [&](const fetch::MetaMismatch&) { return unreadable(); },
          [&](const auto&) { return fault(); }},
      error);
}

/// What to do about a parameter or a datum `provider` does not have for the
/// station: `field` is the Details bar's field that offers others.
[[nodiscard]] QString choose_another(const QString& field,
                                     const QString& provider) {
  return QStringLiteral(
             "Choose another %1 above; %2 has nothing to send for this one.")
      .arg(field, provider);
}

}  // namespace

QString not_refreshed_words(const QString& why) {
  return QStringLiteral("Not refreshed: %1").arg(why);
}

QString waiting_for_lists_words() {
  return QStringLiteral("Waiting for the station lists.");
}

QString fetching_gauge_words(const QString& gauge, const QString& provider) {
  return QStringLiteral("Fetching %1 from %2.").arg(gauge, provider);
}

QString gauge_without_words(const QString& gauge) {
  return QStringLiteral("%1 has no data for the run's time.").arg(gauge);
}

QString gauge_failed_words(const QString& gauge, const QString& why) {
  return QStringLiteral("%1: %2").arg(gauge, why);
}

QString gauge_of_another_time_words(const QString& gauge) {
  return QStringLiteral("The data of %1 are of another time.").arg(gauge);
}

QString gauge_not_drawn_words(const QString& gauge) {
  return QStringLiteral("The data of %1 could not be shown.").arg(gauge);
}

QString pair_gone_words(view::WhyGone why) {
  switch (why) {
    case view::WhyGone::layer_removed:
      return QStringLiteral("The file of the gauge you chose was removed.");
    case view::WhyGone::used_as_run:
      return QStringLiteral("The gauge you chose is used as a model run.");
    case view::WhyGone::no_catalog:
      return QStringLiteral(
          "The station list with the gauge you chose can't be read.");
    case view::WhyGone::not_in_catalog:
      return QStringLiteral("The gauge you chose is not listed any more.");
  }
  std::unreachable();  // the switch is total
}

QString data_from_a_file() {
  return QStringLiteral("The data come from a file");
}

QString data_on_their_way() { return QStringLiteral("Data are on their way"); }

QString not_yet_verified_words() {
  return QStringLiteral(
      "NOAA publishes hourly water levels only once they are verified, some "
      "weeks later.");
}

Message held_back_words(const HeldBack& held) {
  return {.title = QStringLiteral("Not loaded yet."),
          .body = held.requests == 1
                      ? QStringLiteral("The session has no data of this. "
                                       "Loading them takes a request.")
                      : QStringLiteral("The session has no data of this. "
                                       "Loading them takes %1 requests.")
                            .arg(QLocale{}.toString(
                                static_cast<qulonglong>(held.requests))),
          .details = {}};
}

Message unanswered_words(const Unanswered& ended, const QString& provider,
                         view::Published published) {
  return std::visit(
      core::Overloaded{
          [](const Unlisted& unlisted) {
            return unlisted_words(unlisted.station.reason);
          },
          [&provider](const NotOffered& refused) {
            return not_offered_words(refused.problem, provider);
          },
          [&](const Failed& failed) {
            return failure_words(failed.failure, provider, published);
          },
          [&provider](const Stalled&) { return stalled_words(provider); },
          [](const Cancelled&) {
            return Message{.title = QStringLiteral("Download stopped."),
                           .body = QStringLiteral("Retry to fetch the data."),
                           .details = {}};
          },
          [](const HeldBack& held) { return held_back_words(held); }},
      ended);
}

Message failure_words(const fetch::Failure& failure, const QString& provider,
                      view::Published published) {
  Words words = error_words(failure.error, provider);
  if (published == view::Published::once_verified and
      std::holds_alternative<fetch::NoData>(failure.error)) {
    words = {.said = not_yet_verified_words(),
             .next = QStringLiteral(
                 "Choose an earlier range in the Range field above.")};
  }
  return {.title = words.said,
          .body = words.next,
          .details = to_qstring(fetch::describe(failure))};
}

QString progress_words(const FetchProgress& progress) {
  const QString doing = [&] {
    switch (progress.wait) {
      case FetchWait::others:
        return QStringLiteral("Waiting for other requests");
      case FetchWait::server:
        return QStringLiteral("Waiting: the service asked for a pause");
      case FetchWait::none:
        break;
    }
    return progress.units and progress.units->total > 0
               ? QStringLiteral("%1 of %2 requests")
                     .arg(progress.units->done)
                     .arg(progress.units->total)
               : QString{};
  }();
  if (progress.step.count <= 1) {
    return doing.isEmpty() ? QStringLiteral("Starting") : doing;
  }
  const QString step = QStringLiteral("Step %1 of %2")
                           .arg(int{progress.step.number})
                           .arg(int{progress.step.count});
  return doing.isEmpty() ? step : step + QStringLiteral(" · ") + doing;
}

Message stalled_words(const QString& provider) {
  return {.title = QStringLiteral("%1 stopped sending data.").arg(provider),
          .body = QStringLiteral("Nothing arrived for two minutes. Try again."),
          .details = {}};
}

Message not_offered_words(const core::QueryProblem& problem,
                          const QString& provider) {
  return std::visit(
      core::Overloaded{
          [](const core::RangeOutOfBounds&) {
            return Message{
                .title = QStringLiteral("That time range is too far out."),
                .body = QStringLiteral(
                    "Choose a range closer to today in the Range field above."),
                .details = {}};
          },
          [&provider](core::coops::NotOffered why) {
            using enum core::coops::NotOffered;
            const QString said = [why] {
              switch (why) {
                case product:
                  return QStringLiteral(
                      "This station doesn't measure that product.");
                case interval:
                  return QStringLiteral(
                      "This station doesn't offer that product at that "
                      "interval.");
                case predictions:
                  return QStringLiteral(
                      "This station has no tide predictions.");
                case datum:
                  break;
              }
              return QStringLiteral("This station doesn't use that datum.");
            }();
            return Message{
                .title = said,
                .body = choose_another(why == core::coops::NotOffered::datum
                                           ? QStringLiteral("datum")
                                           : QStringLiteral("parameter"),
                                       provider),
                .details = {}};
          },
          [&provider](core::usgs::NotOffered why) {
            using enum core::usgs::NotOffered;
            const QString said = [why] {
              switch (why) {
                case parameter:
                  return QStringLiteral(
                      "This site doesn't measure that parameter.");
                case statistic:
                  return QStringLiteral(
                      "This site doesn't offer that parameter with that "
                      "statistic.");
                case series:
                  break;
              }
              return QStringLiteral("This site has no data series to show.");
            }();
            return Message{
                .title = said,
                .body = choose_another(QStringLiteral("parameter"), provider),
                .details = {}};
          },
          [&provider](const core::gauge::NotOffered&) {
            return Message{
                .title = QStringLiteral("This station doesn't measure that."),
                .body = choose_another(QStringLiteral("parameter"), provider),
                .details = {}};
          }},
      problem);
}

Message unlisted_words(view::UnlistedReason reason) {
  switch (reason) {
    case view::UnlistedReason::no_catalog:
      return {.title = QStringLiteral(
                  "The NOAA CO-OPS station list is still loading."),
              .body = QStringLiteral(
                  "This station's data can be fetched once it's in."),
              .details = {}};
    case view::UnlistedReason::not_in_catalog:
      return {.title = QStringLiteral("NOAA CO-OPS doesn't list this station."),
              .body = QStringLiteral(
                  "Its data can't be fetched until NOAA CO-OPS lists it."),
              .details = {}};
    case view::UnlistedReason::offers_nothing:
      break;
  }
  return {.title = QStringLiteral("NOAA CO-OPS offers no data for this "
                                  "station."),
          .body = {},
          .details = {}};
}

QString gone_label(const view::NoLongerOffered& gone) {
  return std::visit(
      core::Overloaded{
          [](const core::coops::ProductChoice& product) {
            const auto row = view::row_of(view::coops_product_menu, product,
                                          &view::CoopsProductRow::choice);
            // No menu has it: it is a session's, of another version.
            return row ? to_qstring(view::coops_product_menu[*row].label)
                       : QStringLiteral("the saved parameter");
          },
          [](core::coops::Datum datum) {
            return to_qstring(core::to_string(core::coops::to_vertical(datum)));
          }},
      gone);
}

}  // namespace mov::app
