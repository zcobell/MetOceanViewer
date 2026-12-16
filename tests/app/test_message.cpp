// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// Errors as messages (mov/app/message.hpp; docs/gui-design.md §4.6). Every
// message is plain text: a one-line title, a body of sentences, details a
// line per item; text from outside (a server's words, a file's name or
// value) arrives escaped by fetch::printable, so markup and control
// characters stay inert and visible. The toast for the settings read at
// startup is here too.

#include <QChar>
#include <QString>
#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <system_error>
#include <variant>
#include <vector>

#include "mov/app/app_state.hpp"
#include "mov/app/message.hpp"
#include "mov/app/netcdf_queue.hpp"
#include "mov/app/settings_file.hpp"
#include "mov/app/toast.hpp"
#include "mov/core/provider/capabilities.hpp"
#include "mov/core/provider/query.hpp"
#include "mov/fetch/error.hpp"
#include "mov/fetch/thrown.hpp"
#include "mov/io/error.hpp"
#include "mov/io/station_catalog.hpp"
#include "mov/io/wire/origin.hpp"
#include "mov/io/wire/service.hpp"
#include "mov/providers/catalog.hpp"
#include "mov/view/settings.hpp"

namespace {

using mov::app::Message;
using mov::app::to_message;
namespace core = mov::core;
namespace fetch = mov::fetch;
namespace io = mov::io;

/// No control character but a line break, and no line break in the title.
bool plain(const Message& m) {
  const auto clean = [](const QString& s, bool lines) {
    return std::ranges::all_of(s, [lines](QChar c) {
      return (c == u'\n' and lines) or (c.category() != QChar::Other_Control and
                                        c.category() != QChar::Other_Format);
    });
  };
  return not m.title.isEmpty() and not m.body.isEmpty() and
         clean(m.title, false) and clean(m.body, false) and
         clean(m.details, true) and not m.body.front().isLower() and
         m.body.endsWith(u'.');
}

const std::string hostile = "<b>bold</b>\x1b[31m\xe2\x80\xae";  // ESC, U+202E

}  // namespace

TEST_CASE("a fetch failure is a plain message; the server's words are escaped",
          "[app][messages]") {
  const fetch::Failure failure{.error = io::wire::ServiceError::make(
                                   io::wire::Origin::coops_data,
                                   io::wire::ServiceErrc::unknown, hostile),
                               .unit = std::nullopt};
  const Message m = to_message(failure);
  CHECK(plain(m));
  CHECK(m.body.contains(QStringLiteral("<b>bold</b>")));  // inert, shown as is
  CHECK(not m.body.contains(QChar{0x1b}));
  CHECK(not m.body.contains(QChar{0x202e}));
  CHECK(plain(to_message(
      fetch::Failure{.error = fetch::NoData{}, .unit = std::nullopt})));
}

TEST_CASE("a file error is a plain message naming the file, escaped",
          "[app][messages]") {
  const io::Error error = io::FileError{
      .op = io::FileOp::open,
      .path = std::filesystem::path{"/data/" + hostile + ".nc"},
      .ec = std::make_error_code(std::errc::no_such_file_or_directory)};
  const Message m = to_message(error);
  CHECK(plain(m));
  CHECK(m.body.contains(QStringLiteral("<b>bold</b>")));
  CHECK(not m.body.contains(QChar{0x1b}));
  CHECK(to_message(mov::app::ReadError{error}) == m);
}

TEST_CASE("a read that threw says so", "[app][messages]") {
  const Message memory =
      to_message(mov::app::ReadError{fetch::Thrown::out_of_memory});
  const Message bug = to_message(mov::app::ReadError{fetch::Thrown::other});
  CHECK(plain(memory));
  CHECK(plain(bug));
  CHECK(memory.body != bug.body);
}

TEST_CASE("each refresh problem has its own plain message", "[app][messages]") {
  const core::Time a{
      std::chrono::sys_days{std::chrono::year{2026} / std::chrono::June / 1}};
  const core::Time b{
      std::chrono::sys_days{std::chrono::year{2026} / std::chrono::May / 1}};
  const std::vector<mov::providers::RefreshProblem> problems{
      fetch::Failure{.error = fetch::NoData{}, .unit = std::nullopt},
      io::RefreshRefused{io::NotNewer{.current = a, .refreshed = b}},
      io::RefreshRefused{io::TooFewStations{.current = 3000, .refreshed = 10}},
      mov::providers::Incomplete{
          .failed_units = {fetch::LatestRelease{}, fetch::LatestRelease{}}},
      mov::providers::TooFewDatumTables{.current = 900, .refreshed = 12},
  };
  std::vector<QString> bodies;
  for (const auto& problem : problems) {
    const Message m = to_message(problem);
    CHECK(plain(m));
    CHECK(m.title == QStringLiteral("The station list was not updated"));
    bodies.push_back(m.body);
  }
  CHECK(bodies[1].contains(QStringLiteral("2026-05-01")));
  CHECK(bodies[1].contains(QStringLiteral("2026-06-01")));
  CHECK(bodies[2].contains(QStringLiteral("10")));
  CHECK(bodies[3].startsWith(QStringLiteral("2 of")));
  CHECK(to_message(problems[3]).details.count(u'\n') == 1);
  CHECK(bodies[4].contains(QStringLiteral("900")));
}

TEST_CASE("each query problem has its own plain message", "[app][messages]") {
  using enum core::coops::NotOffered;
  using UsgsNotOffered = core::usgs::NotOffered;
  const std::vector<core::QueryProblem> problems{core::RangeOutOfBounds{},
                                                 product,
                                                 interval,
                                                 predictions,
                                                 datum,
                                                 UsgsNotOffered::parameter,
                                                 UsgsNotOffered::statistic,
                                                 UsgsNotOffered::series};
  std::vector<QString> bodies;
  for (const auto& problem : problems) {
    const Message m = to_message(problem);
    CHECK(plain(m));
    for (const QString& seen : bodies) {
      CHECK(m.body != seen);
    }
    bodies.push_back(m.body);
  }
}

TEST_CASE("settings messages: the file, each fault, each rejected value",
          "[app][messages]") {
  const std::filesystem::path file{"/home/u/.config/" + hostile + ".ini"};
  using mov::app::SettingsFileFault;
  for (const auto fault :
       {SettingsFileFault::access, SettingsFileFault::format}) {
    const Message read =
        to_message(mov::app::SettingsReadError{.fault = fault, .file = file});
    CHECK(plain(read));
    CHECK(not read.body.contains(QChar{0x1b}));
    CHECK(plain(to_message(
        mov::app::SettingsWriteError{.cause = fault, .file = file})));
  }
  for (const auto thrown :
       {fetch::Thrown::out_of_memory, fetch::Thrown::other}) {
    CHECK(plain(to_message(
        mov::app::SettingsWriteError{.cause = thrown, .file = file})));
  }

  using mov::view::SettingProblem;
  using mov::view::SettingRejected;
  using mov::view::ValueFault;
  const std::vector<SettingProblem> problems{
      {.key = "updates/enabled",
       .what =
           SettingRejected{.value = hostile, .fault = ValueFault::unreadable}},
      {.key = "map/tileCacheMiB", .what = mov::view::SettingMissing{}},
      {.key = "map/tileCacheMiB",
       .what =
           SettingRejected{.value = "16", .fault = ValueFault::out_of_range}},
  };
  const Message many = to_message(problems);
  CHECK(plain(many));
  CHECK(many.body.startsWith(QStringLiteral("2 ")));
  CHECK(many.details.count(u'\n') == 1);  // the missing key is not listed
  CHECK(many.details.contains(QStringLiteral("<b>bold</b>")));
  CHECK(not many.details.contains(QChar{0x1b}));
  CHECK(plain(to_message(std::span{problems}.first(1))));
}

TEST_CASE("the startup toast tells of an unreadable file or rejected values",
          "[app][messages]") {
  using mov::app::SettingsRead;
  using mov::app::Toast;
  using mov::view::SettingProblem;
  const SettingsRead first_run{
      .parsed = {.settings = {},
                 .problems = {SettingProblem{
                     .key = "updates/enabled",
                     .what = mov::view::SettingMissing{}}}},
      .error = std::nullopt};
  CHECK(not mov::app::settings_read_toast(first_run));

  SettingsRead rejected = first_run;
  rejected.parsed.problems.push_back(SettingProblem{
      .key = "updates/enabled",
      .what = mov::view::SettingRejected{
          .value = "x", .fault = mov::view::ValueFault::unreadable}});
  const auto toast = mov::app::settings_read_toast(rejected);
  const auto kind = [](const Toast& t) { return t.kind; };
  const auto message = [](const Toast& t) { return t.message; };
  CHECK(toast.transform(kind) == Toast::Kind::warning);
  CHECK(toast.transform(message) == to_message(rejected.parsed.problems));

  const mov::app::SettingsReadError error{
      .fault = mov::app::SettingsFileFault::access, .file = "s.ini"};
  const SettingsRead unreadable{.parsed = {}, .error = error};
  CHECK(mov::app::settings_read_toast(unreadable).transform(message) ==
        to_message(error));
}
