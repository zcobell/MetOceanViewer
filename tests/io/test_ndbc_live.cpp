// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// Live probes of the NDBC file rules (label live; they skip unless
// MOV_LIVE_API=1; docs/providers-design.md section 10.5): the id case of
// each directory for ids of four, five and seven characters, the header
// tokens of each file kind, and the month codes of finalized months,
// October to December included once one is finalized (L16; October's `a`
// was verified on 2026-12-13, November's and December's letters not yet).
// The requests are io's targets, sent with Qt Network directly, so io's
// rules are checked without the providers. An unreachable origin skips; a
// changed rule fails. A buoy that stops reporting is neither: each check
// asks several stations and needs one (41002 went silent on 2026-10-03).

#include <QByteArray>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QString>
#include <QUrl>
#include <QVariant>
#include <algorithm>
#include <array>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <cstddef>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <variant>

#include "mov/core/provider/ndbc.hpp"
#include "mov/io/part.hpp"
#include "mov/io/read.hpp"
#include "mov/io/wire/ndbc.hpp"
#include "mov/io/wire/origin.hpp"
#include "mov/test/live.hpp"
#include "mov/test/qt_drive.hpp"

namespace {

namespace wn = mov::io::wire::ndbc;
using mov::core::ndbc::FileKind;
using std::chrono::month;
using std::chrono::year;

struct Response {
  int status = 0;
  QByteArray body;
};

constexpr std::chrono::seconds request_timeout{60};
// The drive outlasts Qt's transfer timeout, so a stalled reply ends as
// Qt's timeout error first.
constexpr std::chrono::seconds drive_bound{90};

// Buoys with standard met files for decades; a check needs one of them.
constexpr std::array<std::string_view, 3> buoys{"41002", "44013", "46042"};
// C-MAN stations with four-character ids (activestations.xml, 2026-10-15).
constexpr std::array<std::string_view, 2> four_character{"KATP", "CWCI"};
constexpr int http_ok = 200;
constexpr int http_not_found = 404;

// Qt's errors that a retry would meet again: changes, not outages.
[[nodiscard]] constexpr bool would_recur(QNetworkReply::NetworkError e) {
  return e == QNetworkReply::SslHandshakeFailedError or
         e == QNetworkReply::TooManyRedirectsError or
         e == QNetworkReply::InsecureRedirectError;
}

// GET of a path on the NDBC origin; skips when the origin cannot be reached
// (no status: DNS, connect, a timeout), fails on a TLS failure or a bad
// redirect.
Response get(QNetworkAccessManager& network, std::string_view path) {
  const std::string url =
      std::string{mov::io::wire::base(mov::io::wire::Origin::ndbc)} +
      std::string{path};
  QNetworkRequest request{QUrl{QString::fromStdString(url)}};
  request.setHeader(QNetworkRequest::UserAgentHeader,
                    QStringLiteral("MetOceanViewer-live-tests"));
  request.setTransferTimeout(
      static_cast<int>(std::chrono::milliseconds{request_timeout}.count()));
  const std::unique_ptr<QNetworkReply> reply{network.get(request)};
  const bool finished = mov::test::drive_until(
      [&reply] { return reply->isFinished(); }, drive_bound);
  if (finished and would_recur(reply->error())) {
    FAIL("NDBC: " << reply->errorString().toStdString() << ": " << url);
  }
  Response out;
  out.status =
      reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
  out.body = reply->readAll();
  if (not finished or out.status == 0) {
    SKIP("NDBC unreachable: " << url);
  }
  return out;
}

Response get(QNetworkAccessManager& network, std::string_view id,
             const wn::File& file) {
  const auto target = wn::file_target(wn::Station::make(id).value(), file);
  REQUIRE(target.has_value());
  return get(network, target->path);
}

// The body read as a standard-met file: at least one column.
void check_parses(const Response& r, FileKind kind) {
  const auto bytes = std::as_bytes(
      std::span{r.body.constData(), static_cast<std::size_t>(r.body.size())});
  const auto reply = wn::read_stdmet(bytes, "", kind, {});
  REQUIRE(reply.has_value());
  const auto* part = std::get_if<mov::io::Read<mov::io::Part>>(&*reply);
  REQUIRE(part != nullptr);
  CHECK(not part->value.columns().empty());
}

// Whether one of `ids` serves a realtime2 file that parses; a station that
// does not is warned about (a silent station, not a changed rule).
bool serves_realtime(QNetworkAccessManager& network,
                     std::span<const std::string_view> ids) {
  for (const std::string_view id : ids) {
    const Response r = get(network, id, wn::Realtime{});
    if (r.status == http_ok) {
      check_parses(r, FileKind::realtime);
      return true;
    }
    WARN("realtime2/" << id << ".txt: HTTP " << r.status);
  }
  return false;
}

}  // namespace

TEST_CASE("ids of four, five and seven characters, by each directory's case",
          "[io][wire][ndbc][live]") {
  mov::test::require_live_api();
  QNetworkAccessManager network;
  // realtime2: upper case only. One of a few four-character ids (C-MAN
  // stations) and one of several five-character buoys must serve.
  CHECK(serves_realtime(network, four_character));
  CHECK(get(network, "/data/realtime2/katp.txt").status == http_not_found);
  CHECK(serves_realtime(network, buoys));
  // A seven-digit station serves realtime2 while it reports (2026-10-16).
  const Response seven = get(network, "4403585", wn::Realtime{});
  if (seven.status == http_ok) {
    check_parses(seven, FileKind::realtime);
  } else {
    WARN("realtime2/4403585.txt: HTTP " << seven.status);
  }
  // Historical: lower case only; a four-character id of the 1970s.
  const Response old = get(network, "EB01", wn::Historical{.year = year{1970}});
  CHECK(old.status == http_ok);
  check_parses(old, FileKind::historical);
  CHECK(get(network, "/data/historical/stdmet/EB01h1970.txt.gz").status ==
        http_not_found);
}

namespace {

// A finalized month: the spelling (its letter, else, October to December
// only, its decimal one) under which the first of the buoys that has the
// month serves it. A month none of them has under either spelling fails.
wn::MonthSpelling probe_month(QNetworkAccessManager& network,
                              std::chrono::year_month ym) {
  constexpr unsigned october = 10;
  const bool late = static_cast<unsigned>(ym.month()) >= october;
  for (const std::string_view id : buoys) {
    const Response letter =
        get(network, id,
            wn::Monthly{.month = ym, .spelling = wn::MonthSpelling::letter});
    if (letter.status == http_ok) {
      check_parses(letter, FileKind::monthly);
      return wn::MonthSpelling::letter;
    }
    if (late) {
      const Response decimal =
          get(network, id,
              wn::Monthly{.month = ym, .spelling = wn::MonthSpelling::decimal});
      if (decimal.status == http_ok) {
        check_parses(decimal, FileKind::monthly);
        return wn::MonthSpelling::decimal;
      }
    }
    WARN(id << " has no file for month " << static_cast<unsigned>(ym.month()));
  }
  FAIL("no buoy has a finalized file for month "
       << static_cast<unsigned>(ym.month()) << " under either spelling");
  return {};
}

}  // namespace

TEST_CASE("the month codes of finalized months",
          "[io][wire][ndbc][live][regression][L16]") {
  mov::test::require_live_api();
  QNetworkAccessManager network;
  const std::chrono::year_month_day today{
      std::chrono::floor<std::chrono::days>(std::chrono::system_clock::now())};
  const auto current = static_cast<unsigned>(today.month());
  // A month is finalized some time after it ends: this year's months up to
  // two back.
  for (unsigned m = 1; m + 2 <= current; ++m) {
    INFO("month " << m);
    CHECK(probe_month(network, today.year() / month{m}) ==
          wn::MonthSpelling::letter);
  }
  // Until last year's h{yyyy} is published (by any of the buoys) its months
  // are monthly files, so October to December can be checked then, each
  // once it is finalized: as above, two months after it ended.
  const year last_year = today.year() - std::chrono::years{1};
  const bool published = std::ranges::any_of(buoys, [&](std::string_view id) {
    return get(network, id, wn::Historical{.year = last_year}).status ==
           http_ok;
  });
  if (not published) {
    for (unsigned m = 10; m <= 12 and (12 - m) + current >= 2; ++m) {
      INFO("month " << m << " of last year");
      // decimal: update section 1.3
      CHECK(probe_month(network, last_year / month{m}) ==
            wn::MonthSpelling::letter);
    }
  } else {
    WARN(
        "last year's months are in its h-file now: October to December are "
        "checked this year from October on (two months after each ends)");
  }
}
