// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// Errors as messages (mov/app/to_message.hpp; docs/gui-design.md §4.6).
// Every message is plain text: a one-line title, a body of sentences,
// details a line per item. Text from outside (a server's words, a file's
// name or value) arrives escaped by fetch::printable, so markup stays inert
// and control characters visible. Each problem is pinned by a phrase of its
// own. The settings toasts are here too.

#include <QChar>
#include <QString>
#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers.hpp>
#include <chrono>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <system_error>
#include <variant>
#include <vector>

#include "mov/app/message.hpp"
#include "mov/app/read_error.hpp"
#include "mov/app/settings_file.hpp"
#include "mov/app/settings_toasts.hpp"
#include "mov/app/to_message.hpp"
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

template <>
struct Catch::StringMaker<mov::app::Message> {
  static std::string convert(const mov::app::Message& m) {
    return "{title: \"" + m.title.toStdString() + "\", body: \"" +
           m.body.toStdString() + "\", details: \"" + m.details.toStdString() +
           "\"}";
  }
};

namespace {

using namespace std::chrono_literals;
using Catch::Matchers::MatcherBase;
using mov::app::Message;
using mov::app::to_message;
namespace core = mov::core;
namespace fetch = mov::fetch;
namespace io = mov::io;

/// No control or format character, a line break allowed or not.
bool clean(const QString& s, bool line_breaks) {
  return std::ranges::all_of(s, [line_breaks](QChar c) {
    return (c == u'\n' and line_breaks) or
           (c.category() != QChar::Other_Control and
            c.category() != QChar::Other_Format);
  });
}

/// A message a toast shows as is.
class PlainMessage final : public MatcherBase<Message> {
 public:
  [[nodiscard]] bool match(const Message& m) const override {
    return not m.title.isEmpty() and clean(m.title, false) and
           not m.body.isEmpty() and clean(m.body, false) and
           not m.body.front().isLower() and m.body.endsWith(u'.') and
           clean(m.details, true);
  }
  [[nodiscard]] std::string describe() const override {
    return "is plain: a one-line title; a body that starts as a sentence "
           "and ends with a full stop; details one item a line; no control "
           "or format character anywhere";
  }
};

PlainMessage is_plain() { return {}; }

/// Whether `m` says `phrase`, in the body or the details.
bool says(const Message& m, const char* phrase) {
  return m.body.contains(QString::fromUtf8(phrase)) or
         m.details.contains(QString::fromUtf8(phrase));
}

/// Markup, an escape sequence and a bidi override: text from outside.
const std::string hostile = "<b>bold</b>\x1b[31m\xe2\x80\xae";  // ESC, U+202E

/// The hostile text arrived escaped: markup as is, no raw control.
bool escaped(const QString& s) {
  return s.contains(QStringLiteral("<b>bold</b>")) and
         not s.contains(QChar{0x1b}) and not s.contains(QChar{0x202e});
}

core::Time day(std::chrono::year_month_day d) {
  return core::Time{std::chrono::sys_days{d}};
}

}  // namespace

// ---- fetches and files ------------------------------------------------------

TEST_CASE("a fetch failure says what failed", "[app][messages]") {
  const Message m = to_message(
      fetch::Failure{.error = fetch::NoData{}, .unit = std::nullopt});
  CHECK_THAT(m, is_plain());
  CHECK(m.title == "The download failed");
  CHECK(says(m, "No data for the request"));
}

TEST_CASE("a server's own words in a failure are escaped", "[app][messages]") {
  const Message m =
      to_message(fetch::Failure{.error = io::wire::ServiceError::make(
                                    io::wire::Origin::coops_data,
                                    io::wire::ServiceErrc::unknown, hostile),
                                .unit = std::nullopt});
  CHECK_THAT(m, is_plain());
  CHECK(escaped(m.body));
}

TEST_CASE("a file error names the file, escaped", "[app][messages]") {
  const io::Error error = io::FileError{
      .op = io::FileOp::open,
      .path = std::filesystem::path{"/data/" + hostile + ".nc"},
      .ec = std::make_error_code(std::errc::no_such_file_or_directory)};
  const Message m = to_message(error);
  CHECK_THAT(m, is_plain());
  CHECK(m.title == "The file could not be read");
  CHECK(says(m, "annot open"));
  CHECK(escaped(m.body));
  CHECK(to_message(mov::app::ReadError{error}) == m);
}

TEST_CASE("a read that threw says why", "[app][messages]") {
  const Message memory =
      to_message(mov::app::ReadError{fetch::Thrown::out_of_memory});
  const Message bug = to_message(mov::app::ReadError{fetch::Thrown::other});
  CHECK_THAT(memory, is_plain());
  CHECK_THAT(bug, is_plain());
  CHECK(memory.title == "The file could not be read");
  CHECK(says(memory, "not enough memory"));
  CHECK(says(bug, "internal error"));
}

// ---- station-list refreshes -------------------------------------------------

namespace {

void check_refresh(const mov::providers::RefreshProblem& problem,
                   std::initializer_list<const char*> phrases) {
  const Message m = to_message(problem);
  CHECK_THAT(m, is_plain());
  CHECK(m.title == "The station list was not updated");
  for (const char* phrase : phrases) {
    INFO(phrase);
    CHECK(says(m, phrase));
  }
}

}  // namespace

TEST_CASE("a refresh whose fetch failed", "[app][messages]") {
  check_refresh(fetch::Failure{.error = fetch::NoData{}, .unit = std::nullopt},
                {"No data for the request"});
}

TEST_CASE("a refresh refused as not newer", "[app][messages]") {
  check_refresh(
      io::RefreshRefused{io::NotNewer{.current = day(2026y / 6 / 1),
                                      .refreshed = day(2026y / 5 / 1)}},
      {"not newer", "made 2026-05-01", "made 2026-06-01"});
}

TEST_CASE("a refresh refused for too few stations", "[app][messages]") {
  check_refresh(
      io::RefreshRefused{io::TooFewStations{.current = 3000, .refreshed = 10}},
      {"has 10 stations", "half of the 3000"});
}

TEST_CASE("an incomplete refresh lists its failed requests",
          "[app][messages]") {
  const mov::providers::Incomplete incomplete{
      .failed_units = {fetch::LatestRelease{}, fetch::LatestRelease{}}};
  check_refresh(incomplete, {"2 of its requests failed", "the latest release"});
  CHECK(to_message(incomplete).details.count(u'\n') == 1);
}

TEST_CASE("a refresh refused for too few datum tables", "[app][messages]") {
  check_refresh(
      mov::providers::TooFewDatumTables{.current = 900, .refreshed = 12},
      {"Only 12 stations came with datum tables", "half of the 900"});
}

// ---- queries ----------------------------------------------------------------

TEST_CASE("each query problem has a phrase of its own", "[app][messages]") {
  struct Row {
    core::QueryProblem problem;
    const char* phrase;
  };
  using enum core::coops::NotOffered;
  using UsgsNotOffered = core::usgs::NotOffered;
  const std::vector<Row> rows{
      {.problem = core::RangeOutOfBounds{}, .phrase = "time range is outside"},
      {.problem = product, .phrase = "does not measure this product"},
      {.problem = interval, .phrase = "at this interval"},
      {.problem = predictions, .phrase = "no tide predictions"},
      {.problem = datum, .phrase = "does not serve this datum"},
      {.problem = UsgsNotOffered::parameter,
       .phrase = "does not measure this parameter"},
      {.problem = UsgsNotOffered::statistic, .phrase = "with this statistic"},
      {.problem = UsgsNotOffered::series, .phrase = "no such series"},
  };
  for (const Row& row : rows) {
    INFO(row.phrase);
    const Message m = to_message(row.problem);
    CHECK_THAT(m, is_plain());
    CHECK(m.title == "This request cannot be sent");
    CHECK(says(m, row.phrase));
  }
}

// ---- settings ---------------------------------------------------------------

TEST_CASE("each settings file fault has a phrase of its own",
          "[app][messages]") {
  using mov::app::SettingsFileFault;
  const std::filesystem::path file{"/home/u/.config/" + hostile + ".ini"};
  struct Row {
    Message message;
    const char* title;
    const char* phrase;
  };
  const std::vector<Row> rows{
      {.message = to_message(mov::app::SettingsReadError{
           .fault = SettingsFileFault::access, .file = file}),
       .title = "Your settings could not be read",
       .phrase = "cannot read"},
      {.message = to_message(mov::app::SettingsReadError{
           .fault = SettingsFileFault::format, .file = file}),
       .title = "Your settings could not be read",
       .phrase = "not a settings file MetOceanViewer can read"},
      {.message = to_message(mov::app::SettingsWriteError{
           .cause = SettingsFileFault::access, .file = file}),
       .title = "Your settings could not be saved",
       .phrase = "cannot write"},
      {.message = to_message(mov::app::SettingsWriteError{
           .cause = SettingsFileFault::format, .file = file}),
       .title = "Your settings could not be saved",
       .phrase = "not a settings file MetOceanViewer can write"},
      {.message = to_message(mov::app::SettingsWriteError{
           .cause = fetch::Thrown::out_of_memory, .file = file}),
       .title = "Your settings could not be saved",
       .phrase = "not enough memory"},
  };
  for (const Row& row : rows) {
    INFO(row.phrase);
    CHECK_THAT(row.message, is_plain());
    CHECK(row.message.title == row.title);
    CHECK(says(row.message, row.phrase));
  }
  CHECK(escaped(rows[0].message.body));
}

TEST_CASE("rejected settings: one message, a line each", "[app][messages]") {
  using mov::view::SettingProblem;
  using mov::view::ValueFault;
  const std::vector<SettingProblem> problems{
      {.key = "updates/enabled",
       .value = hostile,
       .fault = ValueFault::unreadable},
      {.key = "map/tileCacheMiB",
       .value = "16",
       .fault = ValueFault::out_of_range},
  };
  const std::optional<Message> m = to_message(problems);
  REQUIRE(m.has_value());
  const Message& many = *m;
  CHECK_THAT(many, is_plain());
  CHECK(many.title == "Some settings were reset");
  CHECK(says(many, "2 stored settings"));
  CHECK(says(many, "is not one of its values"));
  CHECK(says(many, "map/tileCacheMiB: 16 is out of range"));
  CHECK(many.details.count(u'\n') == 1);
  CHECK(escaped(many.details));
  const std::optional<Message> one = to_message(std::span{problems}.first(1));
  REQUIRE(one.has_value());
  CHECK(says(*one, "A stored setting"));
}

TEST_CASE("no rejected setting, no message", "[app][messages]") {
  CHECK(not to_message(std::span<const mov::view::SettingProblem>{}));
}

TEST_CASE("the startup toast: an unreadable file comes first",
          "[app][messages]") {
  const mov::app::SettingsReadError error{
      .fault = mov::app::SettingsFileFault::access, .file = "s.ini"};
  const mov::app::SettingsReport report{
      .error = error,
      .rejected = {{.key = "updates/enabled",
                    .value = "x",
                    .fault = mov::view::ValueFault::unreadable}}};
  const auto toast = mov::app::settings_report_toast(report);
  const auto message = [](const mov::app::Toast& t) { return t.message; };
  CHECK(toast.transform(message) == to_message(error));
}

TEST_CASE("the startup toast: rejected values, as a warning",
          "[app][messages]") {
  const mov::app::SettingsReport report{
      .error = std::nullopt,
      .rejected = {{.key = "updates/enabled",
                    .value = "x",
                    .fault = mov::view::ValueFault::unreadable}}};
  const auto toast = mov::app::settings_report_toast(report);
  const auto kind = [](const mov::app::Toast& t) { return t.kind; };
  const auto message = [](const mov::app::Toast& t) { return t.message; };
  CHECK(toast.transform(kind) == mov::app::Toast::Kind::warning);
  CHECK(toast.transform(message) == to_message(report.rejected));
}

TEST_CASE("the startup toast: a clean report has none", "[app][messages]") {
  CHECK(not mov::app::settings_report_toast(mov::app::SettingsReport{}));
}

TEST_CASE("a failed settings write is an error toast", "[app][messages]") {
  const mov::app::SettingsWriteError error{
      .cause = mov::app::SettingsFileFault::access, .file = "s.ini"};
  const mov::app::Toast toast = mov::app::settings_write_toast(error);
  CHECK(toast.kind == mov::app::Toast::Kind::error);
  CHECK(toast.message == to_message(error));
  CHECK(not toast.origin);
}
