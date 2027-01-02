// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// What the user reads about an export (mov/app/export_words.hpp;
// docs/chart-design.md §6.4): every reason a format cannot hold a chart,
// every reason a member is left out, and the toast of each end.

#include <QChar>
#include <QString>
#include <algorithm>
#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>
#include <expected>
#include <filesystem>
#include <optional>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

#include "mov/app/chart_page.hpp"
#include "mov/app/export_words.hpp"
#include "mov/app/message.hpp"
#include "mov/app/toast.hpp"
#include "mov/app/write_error.hpp"
#include "mov/core/datum.hpp"
#include "mov/core/quantity.hpp"
#include "mov/core/series_ops.hpp"
#include "mov/core/station.hpp"
#include "mov/core/units.hpp"
#include "mov/fetch/thrown.hpp"
#include "mov/io/error.hpp"
#include "mov/io/series_table.hpp"
#include "mov/io/warning.hpp"
#include "mov/test/must.hpp"
#include "mov/view/compare.hpp"
#include "mov/view/compare_slot.hpp"
#include "mov/view/export.hpp"

namespace {

using mov::app::export_toast;
using mov::app::left_out_lines;
using mov::app::Message;
using mov::app::skipped_line;
using mov::app::to_message;
using mov::app::Toast;
using mov::app::WriteError;
using mov::app::Written;
using mov::view::DataFormat;
using mov::view::ExportProblem;
using mov::view::NothingReason;
using mov::view::NotReady;
namespace core = mov::core;
namespace fetch = mov::fetch;
namespace io = mov::io;
namespace view = mov::view;

const std::filesystem::path file{"/home/u/out/a.csv"};

[[nodiscard]] core::StationKey key(std::string id) {
  return core::StationKey::make(std::move(id)).value();
}
[[nodiscard]] view::NamedStation named(std::string id, std::string name) {
  return {.id = key(std::move(id)),
          .name = core::StationText::make(std::move(name)).value()};
}
[[nodiscard]] view::CompareSlot slot(std::size_t index) {
  return mov::test::must(view::CompareSlot::make(index));
}
[[nodiscard]] view::SkippedMember member(view::SkipReason why) {
  return {.slot = slot(3),
          .station = named("8735180", "Shell Beach"),
          .why = std::move(why)};
}

[[nodiscard]] view::ExportRequest as(DataFormat format) {
  return view::DataExport{.format = format,
                          .series = view::SeriesChoice::shown,
                          .range = view::RangeChoice::whole};
}

/// A sentence or more of plain text.
[[nodiscard]] bool sentences(const QString& s) {
  return not s.isEmpty() and not s.front().isLower() and s.endsWith(u'.') and
         std::ranges::none_of(s, [](QChar c) {
           return c.category() == QChar::Other_Control or
                  c.category() == QChar::Other_Format;
         });
}

const core::QuantityId water_level = core::Quantity::water_level;
const core::QuantityId wind = core::Quantity::wind_speed;

}  // namespace

TEST_CASE("each reason a format cannot hold a chart is worded",
          "[app][export][messages]") {
  struct Row {
    ExportProblem problem;
    DataFormat format;
    std::vector<const char*> phrases;
  };
  const auto nothing = [](NothingReason why) {
    return view::NothingToExport{.why = why, .skipped = {}};
  };
  using enum DataFormat;
  using enum NothingReason;
  const std::vector<Row> rows{
      {.problem = nothing(nothing_there),
       .format = csv,
       .phrases = {"no data"}},
      {.problem = nothing(all_hidden), .format = csv, .phrases = {"hidden"}},
      {.problem = nothing(members_hidden),
       .format = csv,
       .phrases = {"Every station is hidden", "everything fetched"}},
      {.problem = nothing(only_computed),
       .format = imeds,
       .phrases = {"computed", "two series", "CSV"}},
      {.problem = nothing(members_left_out),
       .format = csv,
       .phrases = {"None of the stations"}},
      {.problem = view::NothingToExport{.why = members_left_out,
                                        .skipped = {member(NotReady::failed),
                                                    member(NotReady::loading)}},
       .format = csv,
       .phrases = {"still loading"}},
      {.problem = nothing(only_predictions),
       .format = imeds,
       .phrases = {"only predictions", "Predicted", "CSV"}},
      {.problem = nothing(no_window),
       .format = csv,
       .phrases = {"no time range"}},
      {.problem = nothing(no_samples), .format = csv, .phrases = {"range"}},
      {.problem =
           view::DuplicateStation{
               .station = key("871"), .first = slot(1), .second = slot(3)},
       .format = csv,
       .phrases = {"B and D", "871"}},
      {.problem = view::NoPosition{.station = key("871")},
       .format = station_netcdf,
       .phrases = {"871", "position", "station netCDF", "CSV"}},
      {.problem = view::NoPosition{.station = key("871")},
       .format = imeds,
       .phrases = {"IMEDS"}},
      {.problem = io::DuplicateQuantity{.station = key("871"),
                                        .quantity = water_level},
       .format = csv,
       .phrases = {"871", "water level"}},
      {.problem = view::ImedsOneSeriesPerStation{.station = key("871")},
       .format = imeds,
       .phrases = {"one series", "871", "CSV"}},
      {.problem = view::ImedsOneQuantity{.station = key("872"),
                                         .found = wind,
                                         .first_station = key("871"),
                                         .expected = water_level},
       .format = imeds,
       .phrases = {"one quantity", "872", "wind speed", "871", "water level"}},
      {.problem = io::QuantityConflict{.station = key("872"),
                                       .token = "foo",
                                       .first_station = key("871")},
       .format = station_netcdf,
       .phrases = {"foo", "872", "871", "station netCDF"}},
      {.problem = io::DatumConflict{.station = key("872"),
                                    .quantity = water_level,
                                    .found = core::VerticalDatum::navd88,
                                    .first_station = key("871"),
                                    .expected = core::VerticalDatum::mllw},
       .format = station_netcdf,
       .phrases = {"872", "NAVD88", "871", "MLLW", "one datum per quantity"}},
      {.problem = io::DatumConflict{.station = key("872"),
                                    .quantity = water_level,
                                    .found = core::VerticalDatum::odn,
                                    .first_station = key("871"),
                                    .expected = core::VerticalDatum::cd},
       .format = station_netcdf,
       .phrases = {"Ordnance Datum (Newlyn)", "Chart datum"}},
      {.problem = io::DatumConflict{.station = key("872"),
                                    .quantity = water_level,
                                    .found = std::nullopt,
                                    .first_station = key("871"),
                                    .expected = core::VerticalDatum::mllw},
       .format = imeds,
       .phrases = {"no datum", "MLLW", "IMEDS file holds one datum;"}},
      {.problem = io::UnitConflict{.station = key("872"),
                                   .quantity = water_level,
                                   .found = std::nullopt,
                                   .first_station = key("871"),
                                   .expected = core::LengthUnit::meter},
       .format = imeds,
       .phrases = {"872", "without a unit", "871", "in m"}},
      {.problem =
           view::ImedsOneName{
               .name = "Bay_1", .first = key("871"), .second = key("872")},
       .format = imeds,
       .phrases = {"Bay_1", "871", "872"}},
      {.problem = io::FormatError{.code = io::FormatErrc::noncanonical_unit,
                                  .subject = "unknown"},
       .format = imeds,
       .phrases = {"unit"}},
  };
  for (const Row& row : rows) {
    const Message m = to_message(row.problem, as(row.format));
    INFO(m.body.toStdString());
    CHECK_FALSE(m.title.isEmpty());
    CHECK(sentences(m.body));
    for (const char* phrase : row.phrases) {
      INFO(phrase);
      CHECK(m.body.contains(QString::fromUtf8(phrase)));
    }
  }
}

TEST_CASE("a refusal calls a station by its name, as the headers do",
          "[app][export][messages]") {
  const ExportProblem conflict =
      view::ImedsOneQuantity{.station = key("872"),
                             .found = wind,
                             .first_station = key("871"),
                             .expected = water_level};
  const auto body = [](const ExportProblem& problem,
                       const std::vector<view::NamedStation>& stations) {
    return to_message(problem, as(DataFormat::imeds), stations).body;
  };
  CHECK(body(conflict, {named("871", "Pensacola"), named("872", "Shell Beach")})
            .contains(QStringLiteral("station Pensacola has water level, and "
                                     "station Shell Beach has wind speed")));
  // By its id without a name, and with another's.
  CHECK(body(conflict, {named("871", "Pensacola"), named("872", "")})
            .contains(QStringLiteral("station Pensacola has water level, and "
                                     "station 872 has")));
  CHECK(body(conflict, {named("871", "Bay"), named("872", "Bay")})
            .contains(QStringLiteral("station 871 has water level, and "
                                     "station 872 has")));
  // One name is the trouble here: the ids tell them apart.
  const QString one_name = body(
      view::ImedsOneName{
          .name = "Bay_1", .first = key("871"), .second = key("872")},
      {named("871", "Bay 1"), named("872", "Bay_1")});
  CHECK(one_name.contains(QStringLiteral("stations 871 and 872")));
}

TEST_CASE("an image that shows nothing is worded without the data's choices",
          "[app][export][messages]") {
  const ExportProblem hidden =
      view::NothingToExport{.why = NothingReason::all_hidden, .skipped = {}};
  // Only a data export can ask for every series.
  CHECK(to_message(hidden, as(DataFormat::csv))
            .body.contains(QStringLiteral("all series")));
  CHECK_FALSE(
      to_message(hidden, view::ImageExport{.format = view::ImageFormat::png})
          .body.contains(QStringLiteral("all series")));
  CHECK_FALSE(
      to_message(view::NothingToExport{.why = NothingReason::members_hidden,
                                       .skipped = {}},
                 view::ImageExport{.format = view::ImageFormat::png})
          .body.contains(QStringLiteral("everything")));
}

TEST_CASE("each reason a member is left out has a line",
          "[app][export][messages]") {
  struct Row {
    view::SkipReason why;
    const char* phrase;
  };
  const std::vector<Row> rows{
      {.why = NotReady::loading, .phrase = "still loading"},
      {.why = NotReady::failed, .phrase = "its download failed"},
      {.why = NotReady::stalled, .phrase = "stopped responding"},
      {.why = NotReady::cancelled, .phrase = "was cancelled"},
      {.why = NotReady::not_offered, .phrase = "does not offer"},
      {.why = NotReady::unlisted, .phrase = "station list"},
      {.why = view::SitsOut{view::NoObservations{}},
       .phrase = "no observations"},
      {.why = view::SitsOut{view::NoPredictions{}}, .phrase = "no predictions"},
      {.why = view::SitsOut{view::ResidualUndefined{
           .why = core::ResidualErrc::datum_unknown}},
       .phrase = "observations and predictions can't be subtracted"},
      {.why = view::SitsOut{view::OnlyDirection{}}, .phrase = "a direction"},
      {.why = view::SitsOut{view::NoStationOfRun{}},
       .phrase = "no station of the run here"},
      {.why = view::NoSamples{}, .phrase = "no data in the range"},
      {.why = view::OnlyPredictions{}, .phrase = "only predictions"},
      {.why = view::OnlyComputed{}, .phrase = "only a computed series"},
  };
  for (const Row& row : rows) {
    const QString line = skipped_line(member(row.why));
    INFO(line.toStdString());
    CHECK(line.startsWith(QStringLiteral("D Shell Beach: ")));
    CHECK(line.contains(QString::fromUtf8(row.phrase)));
    CHECK(line.endsWith(QStringLiteral("; not exported")));
  }
  CHECK(skipped_line(member(NotReady::loading)) ==
        QStringLiteral("D Shell Beach: still loading; not exported"));
  // Before the export, under a heading that says it, and in an image.
  CHECK(left_out_lines({.skipped = {member(NotReady::loading)},
                        .stand_ins = {},
                        .out_of_view = {{.slot = slot(1),
                                         .station = named("871", "Bay")}}}) ==
        QStringList{QStringLiteral("D Shell Beach: still loading"),
                    QStringLiteral("B Bay: no data in the visible window")});
  CHECK(mov::app::not_shown_line(member(NotReady::failed)) ==
        QStringLiteral("Not shown: D Shell Beach (its download failed)"));
  CHECK(
      mov::app::computed_lines({.skipped = {},
                                .stand_ins = {},
                                .out_of_view = {},
                                .computed = {"Wind speed"}}) ==
      QStringList{QStringLiteral("Wind speed: computed from its components")});
  // A station without a name is its id.
  CHECK(skipped_line({.slot = slot(0),
                      .station = named("871", ""),
                      .why = NotReady::loading})
            .startsWith(QStringLiteral("A 871: ")));
}

TEST_CASE("members left out are in the refusal's details",
          "[app][export][messages]") {
  const ExportProblem problem = view::NothingToExport{
      .why = NothingReason::members_left_out,
      .skipped = {member(NotReady::loading), member(NotReady::failed)}};
  const Message m = to_message(problem, as(DataFormat::csv));
  CHECK(m.details.count(u'\n') == 1);
  CHECK(m.details.startsWith(skipped_line(member(NotReady::loading))));
}

TEST_CASE("the toast of a written file", "[app][export][messages]") {
  const Toast plain = export_toast(file, Written{}, {});
  CHECK(plain.kind == Toast::Kind::success);
  CHECK(sentences(plain.message.body));
  CHECK(plain.message.body.contains(QStringLiteral("a.csv")));
  CHECK(plain.message.body.contains(QStringLiteral("/home/u/out")));
  CHECK(plain.message.details.isEmpty());
  CHECK_FALSE(plain.origin.has_value());

  // The members left out come first: the writer's notes follow.
  const view::MemberNotes notes{
      .skipped = {member(NotReady::loading)},
      .stand_ins = {{.slot = slot(0), .station = named("870", "Pensacola")},
                    {.slot = slot(2), .station = named("872", "")}},
      .out_of_view = {{.slot = slot(1), .station = named("871", "Bay")}},
      .computed = {"Wind speed", "Wind direction"},
      .altered = {{.of = slot(1),
                   .station = named("871", "Bay"),
                   .series = "Water level",
                   .note = {.moved = "raised 0.12 m",
                            .stated = "datum MSL stated by the user"}}}};
  const Toast noted = export_toast(
      file,
      io::FileWritten{
          .warnings = {{.code = io::WarningCode::rows_omitted, .count = 12},
                       {.code = io::WarningCode::unit_converted,
                        .subject = "water_level"}}},
      notes);
  CHECK(sentences(noted.message.body));
  CHECK(noted.message.body.contains(
      QStringLiteral("2 stations have predictions, not observations.")));
  CHECK(noted.message.body.contains(
      QStringLiteral("1 station has no data in the window.")));
  CHECK(noted.kind == Toast::Kind::success);
  CHECK(noted.message.body.contains(QStringLiteral("1 station was left out")));
  const QStringList lines = noted.message.details.split(u'\n');
  CHECK(noted.message.body.contains(
      QStringLiteral("2 computed series were left out.")));
  CHECK(noted.message.body.contains(
      QStringLiteral("1 series has your changes.")));
  REQUIRE(lines.size() == 8);
  CHECK(lines[0] == skipped_line(notes.skipped[0]));
  CHECK(lines[1] ==
        QStringLiteral("Predicted, not observed: A Pensacola, C 872"));
  CHECK(lines[2] == QStringLiteral("B Bay: no data in the visible window"));
  CHECK(lines[3] ==
        QStringLiteral("Wind speed: computed from its components; not "
                       "exported"));
  CHECK(lines[5] ==
        QStringLiteral("B Bay, Water level: raised 0.12 m; datum MSL stated "
                       "by the user"));
  CHECK(lines[6].contains(QStringLiteral("12")));
  CHECK(lines[7].contains(QStringLiteral("water_level")));
}

TEST_CASE("a change of one station of several names it",
          "[app][export][messages]") {
  const auto line = [](const view::AlteredOf& of) {
    return mov::app::altered_lines(
        {.skipped = {},
         .stand_ins = {},
         .out_of_view = {},
         .computed = {},
         .altered = {{.of = of,
                      .station = named("871", "Bay (Fine mesh)"),
                      .series = "Water level",
                      .note = {.moved = "raised 0.12 m", .stated = ""}}}});
  };
  CHECK(line(view::OnlyStation{}) ==
        QStringList{QStringLiteral("Water level: raised 0.12 m")});
  CHECK(line(view::OneOfSeveral{}) ==
        QStringList{
            QStringLiteral("Bay (Fine mesh), Water level: raised 0.12 m")});
}

TEST_CASE("the toast of a file that may not have reached the disk",
          "[app][export][messages]") {
  const io::FileWritten written{
      .warnings = {{.code = io::WarningCode::rows_omitted, .count = 12}},
      .not_durable =
          io::FileError{.op = io::FileOp::fsync_dir,
                        .path = file,
                        .ec = std::make_error_code(std::errc::io_error)}};
  const view::MemberNotes notes{.skipped = {member(NotReady::loading)},
                                .stand_ins = {},
                                .out_of_view = {}};
  const Toast toast = export_toast(file, written, notes);
  CHECK(toast.kind == Toast::Kind::warning);
  CHECK(sentences(toast.message.body));
  CHECK(toast.message.body.contains(QStringLiteral("a.csv")));
  CHECK(toast.message.body.contains(QStringLiteral("could not confirm")));
  // It is written, so all that is told of a written file is told.
  CHECK(toast.message.body.contains(QStringLiteral("/home/u/out")));
  CHECK(toast.message.body.contains(QStringLiteral("1 station")));
  const QStringList lines = toast.message.details.split(u'\n');
  REQUIRE(lines.size() == 2);
  CHECK(lines[0] == skipped_line(notes.skipped[0]));
  CHECK(lines[1].contains(QStringLiteral("12")));
}

TEST_CASE("the toast of a cancelled export", "[app][export][messages]") {
  const Toast toast = export_toast(
      file, std::unexpected{WriteError{io::Error{io::Cancelled{}}}}, {});
  CHECK(toast.kind == Toast::Kind::info);
  CHECK(toast.message.title == QStringLiteral("Export cancelled"));
  CHECK(sentences(toast.message.body));
}

TEST_CASE("the toast of a failed export", "[app][export][messages]") {
  const auto failed = [](WriteError error) {
    return export_toast(file, std::unexpected{std::move(error)}, {});
  };
  const Toast full = failed(io::Error{io::FileError{
      .op = io::FileOp::write,
      .path = file,
      .ec = std::make_error_code(std::errc::no_space_on_device)}});
  CHECK(full.kind == Toast::Kind::error);
  CHECK(sentences(full.message.body));
  CHECK(full.message.body.contains(QStringLiteral("a.csv")));
  CHECK(full.message.body.contains(QString::fromStdString(
      std::make_error_code(std::errc::no_space_on_device).message())));
  const Toast memory = failed(fetch::Thrown::out_of_memory);
  CHECK(memory.kind == Toast::Kind::error);
  CHECK(memory.message.body.contains(QStringLiteral("not enough memory")));
  CHECK(memory.message.title == full.message.title);
}

TEST_CASE("the toast of an image that could not be made",
          "[app][export][image][messages]") {
  using enum mov::app::ImageExportError;
  std::vector<QString> bodies;
  for (const auto error : {no_room, paint_begin_failed, encode_failed}) {
    CAPTURE(static_cast<int>(error));
    const Toast toast = export_toast(file, std::unexpected{error}, {});
    CHECK(toast.kind == Toast::Kind::error);
    CHECK(sentences(toast.message.body));
    CHECK_FALSE(std::ranges::contains(bodies, toast.message.body));
    bodies.push_back(toast.message.body);
  }
  // What can be done about it.
  CHECK(bodies.front().contains(QStringLiteral("Hide some series")));
}

TEST_CASE("a rename refused because the target is open",
          "[app][export][messages]") {
#if defined(_WIN32)
  constexpr int sharing_violation = 32;  // ERROR_SHARING_VIOLATION
  const std::error_code refused{sharing_violation, std::system_category()};
#else
  const std::error_code refused =
      std::make_error_code(std::errc::permission_denied);
#endif
  const Toast toast = export_toast(
      file,
      std::unexpected{WriteError{io::Error{io::FileError{
          .op = io::FileOp::rename, .path = file, .ec = refused}}}},
      {});
  CHECK(toast.kind == Toast::Kind::error);
  CHECK(sentences(toast.message.body));
  // Elsewhere an open file can be replaced: the refusal has another cause.
#if defined(_WIN32)
  CHECK(toast.message.body.contains(
      QStringLiteral("a.csv could not be replaced. It may be open in another "
                     "program")));
#else
  CHECK_FALSE(toast.message.body.contains(QStringLiteral("another program")));
#endif
}

TEST_CASE("names from outside are shown escaped", "[app][export][messages]") {
  const std::string hostile = "A\x1b[31m\xe2\x80\xae";  // ESC, U+202E
  const QString line = skipped_line({.slot = slot(0),
                                     .station = named("871", hostile),
                                     .why = NotReady::loading});
  CHECK_FALSE(line.contains(QChar{0x1b}));
  CHECK_FALSE(line.contains(QChar{0x202e}));
  CHECK(sentences(to_message(view::NoPosition{.station = key(hostile)},
                             as(DataFormat::imeds))
                      .body));
  CHECK(sentences(
      export_toast(std::filesystem::path{"/tmp/" + hostile}, Written{}, {})
          .message.body));
}
