// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// Sessions (docs/session-format.md): what is written is read back, and what no
// writer writes is refused, or left out when the file is newer.

#include <algorithm>
#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <catch2/generators/catch_generators_range.hpp>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <format>
#include <limits>
#include <memory>
#include <optional>
#include <ranges>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "gzip_test_support.hpp"
#include "mov/core/cancelled.hpp"
#include "mov/core/datum.hpp"
#include "mov/core/hwm.hpp"
#include "mov/core/joined.hpp"
#include "mov/core/provider/coops.hpp"
#include "mov/core/quantity.hpp"
#include "mov/core/sample.hpp"
#include "mov/core/series_settings.hpp"
#include "mov/core/station.hpp"
#include "mov/core/station_table.hpp"
#include "mov/core/stop_token.hpp"
#include "mov/core/time.hpp"
#include "mov/core/timeseries.hpp"
#include "mov/core/to_vector.hpp"
#include "mov/core/units.hpp"
#include "mov/io/error.hpp"
#include "mov/io/file_type.hpp"
#include "mov/io/read.hpp"
#include "mov/io/read_limits.hpp"
#include "mov/io/session.hpp"
#include "mov/io/warning.hpp"
#include "mov/test/fixture.hpp"
#include "mov/test/must.hpp"
#include "mov/test/scratch_dir.hpp"
#include "session_test_support.hpp"
#include "session_text_support.hpp"

namespace {

namespace core = mov::core;
namespace io = mov::io;
namespace limits = mov::io::session_limits;
namespace make = mov::test::session;
using io::FormatErrc;
using io::ParseErrc;
using io::SessionFile;
using io::Warning;
using io::WarningCode;
using mov::test::must;
using mov::test::session::as_version;
using mov::test::session::Damage;
using mov::test::session::damage_of;
using mov::test::session::has;
using mov::test::session::joined;
using mov::test::session::lines_of;
using mov::test::session::parse;
using mov::test::session::refusal_of;
using mov::test::session::with;
using mov::test::session::with_first;
using mov::test::session::written;

// For a session that has it.
template <class T>
T& must_be(std::optional<T>& value) {
  if (not value) {
    throw std::logic_error{"nothing there"};
  }
  return *value;
}
io::CompareLook& look_in(SessionFile& session) {
  if (not session.view.compare) {
    throw std::logic_error{"no comparison"};
  }
  return *session.view.compare;
}
io::SessionCompare& compare_in(SessionFile& session) {
  auto& compare = session.work.compare;
  if (not compare) {
    throw std::logic_error{"no compare in the session"};
  }
  return *compare;
}

// The full session without its first layer and all that refers to it: the
// others keep their data and get their new places.
[[nodiscard]] SessionFile without_its_run() {
  SessionFile session = make::full();
  session.work.layers.erase(session.work.layers.begin());
  session.work.pairing.manual = {{make::place(0, 0), std::nullopt}};
  compare_in(session).measure = io::SeriesMeasure::observed;
  compare_in(session).members.at(4) =
      io::ComparedStation{.station = make::place(0, 1), .shown = true};
  return session;
}

}  // namespace

// ---- round trips ---------------------------------------------------------

TEST_CASE("the smallest session, as it is in the file", "[io][session]") {
  const std::string text = written(make::smallest());
  CHECK(text ==
        R"({"format":"metoceanviewer-session","version":"1.0","requires":[]})"
        "\n"
        R"({"application":"5.0.0","saved":"2026-10-01T00:00:00Z",)"
        R"("display":{"units":"metric","zone":"utc"},)"
        R"("work":{"layers":[],"types":{},)"
        R"("pairing":{"tolerance_m":1000,"manual":[]}},)"
        R"("view":{"camera":{"lat":29.5,"lon":-90,"zoom":7.5},)"
        R"("range":{"latest_ms":259200000}},"answers":0})"
        "\n");
  const auto read = parse(text);
  REQUIRE(read.has_value());
  CHECK(read->value == make::smallest());
  CHECK(read->warnings.empty());
}

TEST_CASE("a session of a pre-release names it, and reads back",
          "[io][session]") {
  SessionFile session = make::smallest();
  session.application = make::text("5.0.0-beta.1");
  const auto read = parse(written(session));
  REQUIRE(read.has_value());
  CHECK(read->value == session);
}

TEST_CASE("everything a session has is read back", "[io][session]") {
  const SessionFile session = make::full();
  const std::string text = written(session);
  const auto read = parse(text);
  REQUIRE(read.has_value());
  CHECK(read->value == session);
  CHECK(read->warnings.empty());
  // Equal numbers can be other bits: the same text is the same numbers.
  CHECK(written(read->value) == text);
}

TEST_CASE("a value keeps its bits, and a missing one its reason",
          "[io][session]") {
  const auto read = parse(written(make::full()));
  REQUIRE(read.has_value());
  const auto& layer =
      std::get<io::SessionStations>(read->value.work.layers.at(0).data);
  const auto levels =
      layer.table->column(core::StationIndex{0}, core::ColumnIndex{0});
  REQUIRE(levels.size() == 4);
  CHECK(std::signbit(must(levels[0].value())));
  CHECK(must(levels[1].value()) == std::numeric_limits<double>::denorm_min());
  CHECK(levels[2].is_dry());
  CHECK(levels[3].is_missing());
  CHECK_FALSE(levels[3].is_dry());
}

TEST_CASE("a file of a session is packed, and is one to detect_file",
          "[io][session]") {
  const mov::test::ScratchDir dir;
  const auto path = dir / "ike.movs";
  const SessionFile session = make::full();
  REQUIRE(io::write_session(path, session).has_value());
  CHECK(mov::test::read_bytes(path).starts_with("\x1f\x8b"));
  const auto detected = io::detect_file(path, {});
  REQUIRE(detected.has_value());
  CHECK(*detected == io::FileDetection{io::FileType::session});
  const auto read = io::read_session(path, {});
  REQUIRE(read.has_value());
  CHECK(read->value == session);

  SECTION("nor packed is it another") {
    const auto plain = dir / "plain.movs";
    mov::test::write_bytes(plain, written(session));
    const auto same = io::read_session(plain, {});
    REQUIRE(same.has_value());
    CHECK(same->value == session);
  }
  SECTION("saved over itself") {
    REQUIRE(io::write_session(path, make::smallest()).has_value());
    const auto other = io::read_session(path, {});
    REQUIRE(other.has_value());
    CHECK(other->value == make::smallest());
  }
}

TEST_CASE("every CO-OPS product keeps its interval", "[io][session]") {
  using namespace core::coops;
  const ProductChoice product = GENERATE(
      ProductChoice{ObservedLevel{.series = Observed::six_minute}},
      ProductChoice{ObservedLevel{.series = Observed::hourly}},
      ProductChoice{ObservedLevel{.series = Observed::one_minute}},
      ProductChoice{PredictedLevel{.interval = PredictionInterval::one}},
      ProductChoice{PredictedLevel{.interval = PredictionInterval::fifteen}},
      ProductChoice{PredictedLevel{.interval = PredictionInterval::sixty}},
      ProductChoice{ObservedVsPredicted{.grid = PairedGrid::six_minute}},
      ProductChoice{ObservedVsPredicted{.grid = PairedGrid::hourly}},
      ProductChoice{Meteorological{.product = Met::wind,
                                   .interval = MetInterval::six_minute}},
      ProductChoice{Meteorological{.product = Met::air_pressure,
                                   .interval = MetInterval::hourly}},
      ProductChoice{AirGap{}});
  SessionFile session = make::smallest();
  session.view.selected = io::StationPick{io::CoopsStation{
      .id = make::id<core::provider::Coops>("8761724"),
      .pick = io::CoopsPick{.product = product,
                            .datum = Datum::mllw,
                            .datum_by = io::DatumPickedBy::by_default}}};
  const std::string text = written(session);
  CAPTURE(text);
  const auto read = parse(text);
  REQUIRE(read.has_value());
  CHECK(read->value == session);
}

TEST_CASE("a station without a pick, and a mark, can be selected",
          "[io][session]") {
  using Selected = std::variant<io::StationPick, io::LayerMark>;
  const Selected selected = GENERATE(
      Selected{io::StationPick{
          io::CoopsStation{.id = make::id<core::provider::Coops>("8761724")}}},
      Selected{io::StationPick{io::UsgsStation{
          .id = make::id<core::provider::Usgs>("USGS-07374000")}}},
      Selected{io::StationPick{
          io::NdbcStation{.id = make::id<core::provider::Ndbc>("42040")}}},
      Selected{io::StationPick{make::place(1, 1)}},
      Selected{io::LayerMark{.layer = io::LayerIndex{2}, .mark = 1}});
  SessionFile session = make::full();
  session.view.selected = selected;
  const auto read = parse(written(session));
  REQUIRE(read.has_value());
  CHECK(read->value.view.selected == selected);
}

TEST_CASE("what Compare draws is read back", "[io][session]") {
  const io::SessionMeasure measure = GENERATE(
      io::SessionMeasure{io::SeriesMeasure::observed},
      io::SessionMeasure{io::SeriesMeasure::predicted},
      io::SessionMeasure{io::SeriesMeasure::residual},
      io::SessionMeasure{io::ModelMeasure{.layer = io::LayerIndex{1}}},
      io::SessionMeasure{io::ModelMinusObserved{.layer = io::LayerIndex{1}}});
  SessionFile session = make::full();
  compare_in(session).measure = measure;
  const auto read = parse(written(session));
  REQUIRE(read.has_value());
  CHECK(must(read->value.work.compare).measure == measure);
}

TEST_CASE("Compare's range need not have been anything yet", "[io][session]") {
  SessionFile session = make::full();
  look_in(session).at = std::nullopt;
  const auto read = parse(written(session));
  REQUIRE(read.has_value());
  CHECK(read->value == session);
}

TEST_CASE("a site's own datum is not written, and may be", "[io][session]") {
  SessionFile session = make::full();
  auto& site = std::get<io::UsgsStation>(
      must_be(compare_in(session).members.at(2)).station);
  must_be(site.pick).datum_by = io::DatumPickedBy::by_default;
  const std::string text = written(session);
  constexpr std::string_view pick =
      R"("parameter":"00065","sublocation":"Lock"})";
  REQUIRE(text.contains(pick));
  CHECK(must(parse(text)).value == session);
  CHECK(must(parse(with_first(text, pick,
                              R"("parameter":"00065","sublocation":"Lock",)"
                              R"("datum_by":"default"})")))
            .value == session);
}

TEST_CASE("the look at the comparison is there when that is", "[io][session]") {
  const std::string text = written(make::full());
  constexpr std::string_view look =
      R"("compare":{"at":{"from":1790812800000,"to":1790816400000},)"
      R"("highlighted":2,"comparing":true},)";
  CHECK(must(damage_of(parse(with(text, look, "")))).code ==
        ParseErrc::bad_member);
  const std::string none = written(make::smallest());
  CHECK(must(damage_of(parse(with(none, R"("latest_ms":259200000}})",
                                  R"("latest_ms":259200000},)"
                                  R"("compare":{"comparing":true}})"))))
            .code == ParseErrc::bad_member);
}

TEST_CASE("dry samples are written as runs", "[io][session]") {
  using core::Dry;
  using core::Sample;
  const Sample wet = core::finite_or_missing(1.0);
  const auto [samples, dry] = GENERATE_COPY(
      std::pair{std::vector<Sample>{wet, Sample{}, wet}, std::string{}},
      std::pair{std::vector<Sample>{Dry{}, Dry{}, Dry{}},
                std::string{R"(,"dry":[[0,3]])"}},
      std::pair{std::vector<Sample>{Dry{}, wet, Dry{}, Dry{}, Sample{}, Dry{}},
                std::string{R"(,"dry":[[0,1],[2,2],[5,1]])"}});
  SessionFile session = make::smallest();
  const auto times = core::to_vector(
      std::views::iota(std::int64_t{0},
                       static_cast<std::int64_t>(samples.size())) |
      std::views::transform([](std::int64_t i) { return make::at(i); }));
  session.work.layers = {make::station_layer(
      "a",
      core::StationTable::make(
          {core::Variable{.meta = make::meta(core::Quantity::water_level),
                          .per_station = {samples}}},
          {times},
          {core::StationRow{.station = make::file_station("a", ""), .axis = 0}})
          .value())};
  const std::string text = written(session);
  CHECK(lines_of(text).back().ends_with("]" + dry + "}}"));
  const auto read = parse(text);
  REQUIRE(read.has_value());
  CHECK(read->value == session);
}

TEST_CASE("axes that are the same are in the file once", "[io][session]") {
  const auto lines = lines_of(written(make::full()));
  CHECK(std::ranges::count_if(lines, [](const std::string& line) {
          return line.starts_with(R"({"axis")");
        }) == 2);
  CHECK(std::ranges::contains(
      lines, R"({"axis":[[1790812800000,360000,3],[1790816400000,1,1]]})"));
}

TEST_CASE("each layer owns its axes", "[io][session]") {
  // Two layers and four answers' series have the first axis: the copies are
  // the readers' matter, and the stations of one layer share one.
  const auto read = parse(written(make::full()));
  REQUIRE(read.has_value());
  const auto& layers = read->value.work.layers;
  const auto times_of = [&layers](std::size_t l) {
    return std::get<io::SessionStations>(layers.at(l).data)
        .table->times(core::StationIndex{0});
  };
  CHECK(std::ranges::equal(times_of(0), times_of(1)));
  CHECK(times_of(0).data() != times_of(1).data());
}

TEST_CASE("the files of version 1.0 are read as they always were",
          "[io][session]") {
  struct Case {
    std::string_view file;
    SessionFile session;
  };
  const Case c =
      GENERATE(Case{"smallest", make::smallest()}, Case{"full", make::full()},
               Case{"worked_example", make::worked_example()});
  const auto path =
      mov::test::fixture(std::format("io/session/{}.jsonl", c.file));
  CAPTURE(path);
  const auto read = io::read_session(path, {});
  REQUIRE(read.has_value());
  CHECK(read->value == c.session);
  CHECK(written(c.session) == mov::test::read_bytes(path));
}

TEST_CASE("a file from before the runs against the tide is read as it was",
          "[io][session]") {
  const auto path = mov::test::fixture("io/session/full_before_tide.jsonl");
  const auto read = io::read_session(path, {});
  REQUIRE(read.has_value());
  CHECK(read->warnings.empty());
  CHECK(read->value.work.pairing.against_tide.empty());
  CHECK(read->value == make::full());
}

TEST_CASE("the runs that are compared with the predicted tide",
          "[io][session]") {
  SessionFile session = make::full();
  session.work.pairing.against_tide = {io::LayerIndex{0}};
  const std::string text = written(session);
  CHECK(text.contains(R"(}],"against_tide":[0]})"));
  const auto read = parse(text);
  REQUIRE(read.has_value());
  CHECK(read->warnings.empty());
  CHECK(read->value == session);

  SECTION("are not in the file without one") {
    CHECK_FALSE(written(make::full()).contains("against_tide"));
  }
  SECTION("go with their layer") {
    const auto newer = parse(as_version(
        with_first(text, R"("role":"model")", R"("role":"forecast")"), "1.1"));
    REQUIRE(newer.has_value());
    CHECK(newer->value == without_its_run());
  }
  SECTION("are runs of the file, each once") {
    const auto [list, code] =
        GENERATE(std::pair{std::string_view{"[1]"}, ParseErrc::bad_member},
                 std::pair{std::string_view{"[2]"}, ParseErrc::out_of_range},
                 std::pair{std::string_view{"[3]"}, ParseErrc::out_of_range},
                 std::pair{std::string_view{"[-1]"}, ParseErrc::out_of_range},
                 std::pair{std::string_view{"[0,0]"}, ParseErrc::bad_member},
                 std::pair{std::string_view{"0"}, ParseErrc::bad_member});
    CAPTURE(list);
    const auto damage =
        damage_of(parse(with(text, R"("against_tide":[0])",
                             std::format(R"("against_tide":{})", list))));
    CHECK(must(damage).code == code);
  }
}

TEST_CASE("a packed file of version 1.0", "[io][session]") {
  const auto read =
      io::read_session(mov::test::fixture("io/session/full.movs"), {});
  REQUIRE(read.has_value());
  CHECK(read->value == make::full());
}

TEST_CASE("numbers at the edges of a double", "[io][session]") {
  const auto zoom = [](std::string_view number) {
    const auto read = parse(with(written(make::smallest()), R"("zoom":7.5)",
                                 std::format(R"("zoom":{})", number)));
    REQUIRE(read.has_value());
    return read->value.view.camera.zoom;
  };
  // An integer has no sign at zero.
  CHECK_FALSE(std::signbit(zoom("-0")));
  CHECK(std::signbit(zoom("-0.0")));
  // Too small for a double, and nearest to zero: no error.
  CHECK(zoom("1e-400") == 0.0);
  CHECK(std::signbit(zoom("-1e-400")));
}

// ---- line 1 --------------------------------------------------------------

TEST_CASE("line 1 is at most 4 KiB with all that it can carry",
          "[io][session]") {
  // It carries nothing of the session: it is the same line for each.
  const auto first = lines_of(written(make::full())).at(0);
  CHECK(first ==
        R"({"format":"metoceanviewer-session","version":"1.0","requires":[]})");
  CHECK(first.size() + 1 <= limits::first_line_bytes);
  CHECK(limits::first_line_bytes == 4096);
}

TEST_CASE("a line 1 past its limit is no session's", "[io][session]") {
  const std::string text = written(make::smallest());
  const auto padded = [&text](std::size_t bytes) {
    const auto line_end = text.find('\n');
    return std::string{text}.insert(line_end - 1,
                                    std::string(bytes - line_end - 1, ' '));
  };
  const std::string longest = padded(limits::first_line_bytes);
  REQUIRE(longest.find('\n') + 1 == limits::first_line_bytes);
  CHECK(parse(longest).has_value());
  CHECK(refusal_of(parse(padded(limits::first_line_bytes + 1))) ==
        FormatErrc::not_this_format);
}

TEST_CASE("a file that is no session is told from a damaged one",
          "[io][session]") {
  const std::string text =
      GENERATE(as<std::string>{}, "", "\n", "{}\n", "[]\n", "not a session\n",
               R"({"format":"metoceanviewer-station-catalog","version":"1.0"})",
               "\x89PNG", std::string(100'000, 'x'));
  CAPTURE(text.substr(0, 80));
  CHECK(refusal_of(parse(text)) == FormatErrc::not_this_format);
}

TEST_CASE("the version says whether a file can be read", "[io][session]") {
  const std::string text = written(make::full());
  SECTION("a newer major version") {
    const std::string version = GENERATE("2.0", "10.3");
    CHECK(refusal_of(parse(as_version(text, version))) ==
          FormatErrc::unsupported_version);
  }
  SECTION("no version") {
    const std::string version = GENERATE("", "1", "1.", "one", "1.0.0", "01.0");
    CHECK(refusal_of(parse(as_version(text, version))) ==
          FormatErrc::bad_version);
  }
  SECTION("a newer minor version, and nothing new in it") {
    const auto read = parse(as_version(text, "1.7"));
    REQUIRE(read.has_value());
    CHECK(read->value == make::full());
    CHECK(read->warnings ==
          std::vector<Warning>{
              {.code = WarningCode::minor_newer, .subject = "1.7"}});
  }
  SECTION("something that one must know to read it") {
    const std::string version = GENERATE("1.0", "1.1");
    const auto read = parse(with(as_version(text, version), R"("requires":[])",
                                 R"("requires":["binary-series"])"));
    REQUIRE(refusal_of(read) == FormatErrc::unsupported_feature);
    CHECK(std::get<io::FormatError>(read.error()).subject == "binary-series");
  }
  SECTION("line 1 is damaged") {
    const std::string wrong =
        GENERATE(R"("requires":{})", R"("requires":[1])", R"("other":[])",
                 R"("requires":[],"x":1)", R"("requires":null)");
    CAPTURE(wrong);
    CHECK(damage_of(parse(with(text, R"("requires":[])", wrong))) ==
          Damage{.code = ParseErrc::bad_member, .line = 1});
  }
}

// ---- a newer minor version -----------------------------------------------

TEST_CASE("a member that is not known", "[io][session]") {
  // Where each object of the format opens.
  const std::string_view object = GENERATE(
      R"({"application")", R"({"units":"english")", R"({"layers":[)",
      R"({"name":"Ike, run 3")", R"({"kind":"adcirc_netcdf")", R"({"slot":2})",
      R"({"rgb":[)", R"({"quantity":"salt")",
      R"({"quantity":"water_level_prediction","unit":"ft")", R"({"rebase_m")",
      R"({"id":"8761724","name":"Gr)", R"({"x":500000.25)",
      R"({"unit":"ft","breaks_m")", R"({"intercept")", R"({"tolerance_m")",
      R"({"layer":0,"station":0,"with")", R"({"at":{"from")",
      R"({"of":"model_minus_observed")", R"({"slot":0,"shown":true)",
      R"({"camera")", R"({"lat":29.5,"lon":-90,"zoom")", R"({"answer":{)",
      R"({"role":"observed","quantity")", R"({"range":{"latest_ms":3600000})",
      R"({"latest_ms":3600000})", R"({"axis":[[1790812800000)",
      R"({"layer":0,"station":0,"column":0)",
      R"({"series":{"layer":0,"station":0,"column":0)",
      R"({"layer":2,"mark":[)", R"({"answer":0,"column":0)");
  CAPTURE(object);
  const std::string text =
      with_first(written(make::full()), object,
                 R"({"later":{"a":[1]},)" + std::string{object.substr(1)});
  SECTION("is damage in a file of this version") {
    CHECK(must(damage_of(parse(text))).code == ParseErrc::bad_member);
  }
  SECTION("is ignored, and said, in a newer one") {
    const auto read = parse(as_version(text, "1.1"));
    REQUIRE(read.has_value());
    CHECK(read->value == make::full());
    REQUIRE(read->warnings.size() == 2);
    CHECK(read->warnings.at(1).code == WarningCode::newer_content_ignored);
    CHECK(read->warnings.at(1).subject.contains("later"));
  }
}

TEST_CASE("a line that is not known", "[io][session]") {
  auto lines = lines_of(written(make::full()));
  const std::size_t at = GENERATE_COPY(range(std::size_t{2}, lines.size() + 1));
  lines.insert(lines.begin() + static_cast<std::ptrdiff_t>(at),
               R"({"notes":["a","b"]})");
  CHECK(damage_of(parse(joined(lines))) ==
        Damage{.code = ParseErrc::bad_member, .line = at + 1});
  const auto read = parse(as_version(joined(lines), "1.1"));
  REQUIRE(read.has_value());
  CHECK(read->value == make::full());
  CHECK(has(read->warnings, WarningCode::newer_content_ignored, "notes"));
}

// Every word is known, and they do not go together: a height would be wrong.
TEST_CASE("a layer whose settings do not fit its columns is left out",
          "[io][session]") {
  constexpr std::string_view stated =
      R"({"quantity":"water_level_prediction","unit":"ft","datum":"MSL"})";
  struct Case {
    std::string_view what;  // the column and the fault
    std::string_view is;
    std::string_view becomes;
  };
  const Case c = GENERATE_COPY(
      Case{"water_level: leaves_another_datum", R"("from":"NAVD88")",
           R"("from":"MLLW")"},
      Case{"water_level: same_datum", R"("onto":"MSL")", R"("onto":"NAVD88")"},
      Case{"salt: not_a_height", R"({"add":273.15})", R"({"raise_m":1})"},
      Case{"water_level: unit_known", R"("datum":"NAVD88","shift":{"rebase_m")",
           R"("datum":"NAVD88","stated":{"unit":"ft"},"shift":{"rebase_m")"},
      Case{"value: quantity_taken", stated,
           R"({"quantity":"water_level","unit":"ft"})"},
      Case{"value: unit_of_another_kind", stated,
           R"({"quantity":"water_level_prediction","unit":"kt"})"},
      Case{"value: not_finite", R"({"raise_m":-0.5})",
           R"({"raise_m":1.7e308})"});
  CAPTURE(c.what);
  const std::string_view version = GENERATE("1.0", "1.1");
  const auto read =
      parse(as_version(with(written(make::full()), c.is, c.becomes), version));
  REQUIRE(read.has_value());
  CHECK(read->value == without_its_run());
  CHECK(has(read->warnings, WarningCode::session_settings_unfit,
            std::format("Ike, run 3: {}", c.what)));
  CHECK_FALSE(std::ranges::contains(
      read->warnings, WarningCode::session_layer_dropped, &io::Warning::code));
  CHECK(has(read->warnings, WarningCode::session_measure_replaced,
            "model_minus_observed"));
}

// As a session of a file of which the reader knew less when it was saved.
TEST_CASE("a layer that states what its column says is kept", "[io][session]") {
  constexpr std::string_view column{R"("datum":"NAVD88","shift":{"rebase_m")"};
  const std::string_view stated = GENERATE(
      R"("datum":"NAVD88","stated":{"unit":"m"},"shift":{"rebase_m")",
      R"("datum":"NAVD88","stated":{"quantity":"water_level","unit":"m","datum":"NAVD88"},"shift":{"rebase_m")");
  const auto read = parse(with(written(make::full()), column, stated));
  REQUIRE(read.has_value());
  CHECK(read->warnings.empty());
  CHECK(read->value == make::full());
}

// Zero is no shift, whoever wrote it.
TEST_CASE("a layer raised by nothing is not raised", "[io][session]") {
  const auto read = parse(
      with(written(make::full()), R"({"raise_m":-0.5})", R"({"raise_m":0})"));
  REQUIRE(read.has_value());
  CHECK(read->warnings.empty());
  const auto& settings =
      std::get<io::SessionStations>(read->value.work.layers.at(0).data)
          .settings;
  CHECK_FALSE(settings.column(core::ColumnIndex{2}).shift.has_value());
}

TEST_CASE("a layer with a word that is not known is left out",
          "[io][session]") {
  const auto change =
      GENERATE(std::pair{R"("role":"model")", R"("role":"ensemble")"},
               std::pair{R"("onto":"MSL")", R"("onto":"Mars")"},
               std::pair{R"("from":"NAVD88")", R"("from":"Mars")"},
               std::pair{R"("stated":{"quantity":"water_level_prediction")",
                         R"("stated":{"quantity":"later")"});
  const std::string text =
      with(written(make::full()), change.first, change.second);
  CAPTURE(change.second);
  CHECK(damage_of(parse(text)) ==
        Damage{.code = ParseErrc::bad_member, .line = 2});

  const auto read = parse(as_version(text, "1.1"));
  REQUIRE(read.has_value());
  CHECK(has(read->warnings, WarningCode::session_layer_dropped, "Ike, run 3"));
  CHECK(has(read->warnings, WarningCode::session_measure_replaced,
            "model_minus_observed"));
  const SessionFile expected = without_its_run();
  CHECK(read->value.work.pairing == expected.work.pairing);
  CHECK(read->value.work.compare == expected.work.compare);
  CHECK(read->value == expected);
}

TEST_CASE("a kind of layer that is not known is left out with its lines",
          "[io][session]") {
  const std::string layer = R"({"name":"Track","source":"t.txt","shown":true,)"
                            R"("track":{"points":3}},)";
  auto lines = lines_of(written(make::smallest()));
  lines.at(1) = with(lines.at(1), R"("layers":[)",
                     R"("layers":[)" + layer.substr(0, layer.size() - 1));
  lines.emplace_back(R"({"track":{"layer":0,"lon":[1,2,3]}})");
  CHECK(damage_of(parse(joined(lines))) ==
        Damage{.code = ParseErrc::bad_member, .line = 2});
  const auto read = parse(as_version(joined(lines), "1.1"));
  REQUIRE(read.has_value());
  CHECK(read->value == make::smallest());
  CHECK(has(read->warnings, WarningCode::session_layer_dropped, "Track"));

  SECTION("also when its data are of a kind that is") {
    lines.back() = R"({"axis":[[0,1,1]]})";
    lines.emplace_back(
        R"({"series":{"layer":0,"station":0,"column":0,"axis":0,"value":[1]}})");
    CHECK(parse(as_version(joined(lines), "1.1")).has_value());
  }
}

TEST_CASE("a station of a network that is not known", "[io][session]") {
  const std::string text = written(make::full());
  SECTION("is not compared, and the highlight goes with it") {
    const auto read = parse(
        as_version(with(text, R"("shown":false,"station":{"network":"usgs")",
                        R"("shown":false,"station":{"network":"bom")"),
                   "1.1"));
    REQUIRE(read.has_value());
    CHECK(has(read->warnings, WarningCode::session_station_dropped,
              "USGS-07374000"));
    SessionFile expected = make::full();
    compare_in(expected).members.at(2) = std::nullopt;
    look_in(expected).highlighted = std::nullopt;
    CHECK(read->value == expected);
  }
  SECTION("is not selected") {
    const auto read =
        parse(as_version(with(text, R"("selected":{"network":"noaa_coops")",
                              R"("selected":{"network":"bom")"),
                         "1.1"));
    REQUIRE(read.has_value());
    CHECK(
        has(read->warnings, WarningCode::session_selection_dropped, "8761724"));
    SessionFile expected = make::full();
    expected.view.selected = std::nullopt;
    CHECK(read->value == expected);
  }
  SECTION("has no pair") {
    const auto read =
        parse(as_version(with(text, R"("with":{"network":"noaa_coops")",
                              R"("with":{"network":"bom")"),
                         "1.1"));
    REQUIRE(read.has_value());
    SessionFile expected = make::full();
    expected.work.pairing.manual.erase(expected.work.pairing.manual.begin());
    CHECK(read->value == expected);
    CHECK(has(read->warnings, WarningCode::session_pair_dropped, "8761724"));
  }
  SECTION("has no answer") {
    const auto read = parse(
        as_version(with(text,
                        R"("station":{"network":"usgs","id":"USGS-07374000",)"
                        R"("parameter":"00065","sublocation":"Lock"},"at":)",
                        R"("station":{"network":"bom","id":"1"},"at":)"),
                   "1.1"));
    REQUIRE(read.has_value());
    CHECK(has(read->warnings, WarningCode::session_answer_dropped, ""));
    SessionFile expected = make::full();
    expected.answers.erase(expected.answers.begin() + 1);
    CHECK(read->value == expected);
  }
  SECTION("in a layer has no source") {
    const auto read = parse(
        as_version(with_first(text, R"("epsg":26915},"network":"noaa_coops")",
                              R"("epsg":26915},"network":"bom")"),
                   "1.1"));
    REQUIRE(read.has_value());
    const auto& layer =
        std::get<io::SessionStations>(read->value.work.layers.at(0).data);
    CHECK_FALSE(layer.table->station(core::StationIndex{0}).source.has_value());
  }
}

TEST_CASE("a product, a measure or a unit system that is not known",
          "[io][session]") {
  const std::string text = written(make::full());
  SECTION("a product") {
    const auto read = parse(as_version(
        with_first(text, R"("product":"water_level")", R"("product":"waves")"),
        "1.1"));
    REQUIRE(read.has_value());
    CHECK(has(read->warnings, WarningCode::session_station_dropped, "8761724"));
  }
  SECTION("a product at an interval that it does not have") {
    const std::string wrong =
        with_first(text, R"("interval":"6m")", R"("interval":"7m")");
    CHECK(damage_of(parse(wrong)) ==
          Damage{.code = ParseErrc::bad_member, .line = 2});
    CHECK(parse(as_version(wrong, "1.1")).has_value());
  }
  SECTION("a kind of file says nothing") {
    const std::string later =
        with(text, R"("kind":"adcirc_netcdf")", R"("kind":"grib")");
    CHECK(damage_of(parse(later)) ==
          Damage{.code = ParseErrc::bad_member, .line = 2});
    const auto read = parse(as_version(later, "1.1"));
    REQUIRE(read.has_value());
    CHECK(has(read->warnings, WarningCode::newer_content_ignored,
              "work.layers[].stations.kind=grib"));
    SessionFile expected = make::full();
    std::get<io::SessionStations>(expected.work.layers.at(0).data).kind =
        std::nullopt;
    CHECK(read->value == expected);
  }
  SECTION("a line's style is solid") {
    const std::string later =
        with(text, R"("line":"long_dashes")", R"("line":"wavy")");
    CHECK(damage_of(parse(later)) ==
          Damage{.code = ParseErrc::bad_member, .line = 2});
    const auto read = parse(as_version(later, "1.1"));
    REQUIRE(read.has_value());
    CHECK(has(read->warnings, WarningCode::newer_content_ignored,
              "work.layers[].stations.line=wavy"));
    SessionFile expected = make::full();
    std::get<io::SessionStations>(expected.work.layers.at(0).data).line =
        io::LineStyle::solid;
    CHECK(read->value == expected);
  }
  SECTION("a picked datum is none") {
    const std::string later =
        with(text, R"("picked_datum":"MLLW")", R"("picked_datum":"MARS")");
    CHECK(damage_of(parse(later)) ==
          Damage{.code = ParseErrc::bad_member, .line = 2});
    const auto read = parse(as_version(later, "1.1"));
    REQUIRE(read.has_value());
    CHECK(has(read->warnings, WarningCode::newer_content_ignored,
              "view.picked_datum=MARS"));
    CHECK_FALSE(read->value.view.picked_datum.has_value());
  }
  SECTION("a measure is the observations") {
    const auto read = parse(as_version(
        with(text, R"("of":"model_minus_observed")", R"("of":"spectrum")"),
        "1.1"));
    REQUIRE(read.has_value());
    CHECK(must(read->value.work.compare).measure ==
          io::SessionMeasure{io::SeriesMeasure::observed});
    CHECK(
        has(read->warnings, WarningCode::session_measure_replaced, "spectrum"));
  }
  SECTION("a unit system is none") {
    const auto read = parse(as_version(
        with(text, R"("units":"english")", R"("units":"nautical")"), "1.1"));
    REQUIRE(read.has_value());
    CHECK_FALSE(read->value.display.units.has_value());
    CHECK(has(read->warnings, WarningCode::newer_content_ignored,
              "display.units=nautical"));
  }
}

// ---- damage --------------------------------------------------------------

TEST_CASE("a cut file is never read", "[io][session]") {
  const std::string text = written(make::full());
  SECTION("not packed") {
    // At each end of a line, one byte before and after it, and between them
    // now and then. The last line end is not missed.
    for (std::size_t size = 0; size + 1 < text.size(); ++size) {
      const bool at_an_end =
          text.find('\n', size == 0 ? 0 : size - 1) <= size + 1;
      if ((at_an_end or size % 31 == 0) and
          parse(std::string_view{text}.substr(0, size))) {
        FAIL("cut at " << size);
      }
    }
    CHECK(parse(std::string_view{text}.substr(0, text.size() - 1)));
  }
  SECTION("packed") {
    const std::string packed = mov::test::gzip_of(text);
    for (std::size_t size = 0; size < packed.size(); ++size) {
      if ((size % 7 == 0 or size + 12 > packed.size()) and
          parse(std::string_view{packed}.substr(0, size))) {
        FAIL("cut at " << size);
      }
    }
    CHECK(parse(packed).has_value());
  }
}

// No data line tells of an answer without series: only the count in line 2
// does.
TEST_CASE("a file cut before an answer without series", "[io][session]") {
  SessionFile session = make::smallest();
  session.answers = {make::full().answers.at(2)};
  REQUIRE(session.answers.front().series.empty());
  auto lines = lines_of(written(session));
  REQUIRE(lines.size() == 3);
  lines.pop_back();
  CHECK(damage_of(parse(joined(lines))) ==
        Damage{.code = ParseErrc::count_mismatch, .line = 2});
}

TEST_CASE("a line that is missing, twice there or elsewhere", "[io][session]") {
  const auto lines = lines_of(written(make::full()));
  const auto starts = [&lines](std::string_view with) {
    return static_cast<std::size_t>(std::ranges::distance(
        lines.begin(),
        std::ranges::find_if(lines, [with](const std::string& line) {
          return line.starts_with(with);
        })));
  };
  const std::size_t first_axis = starts(R"({"axis")");
  const std::size_t first_data = starts(R"({"series")");
  REQUIRE(first_axis == 5);
  REQUIRE(first_data == 7);

  SECTION("missing") {
    const std::size_t at = GENERATE_COPY(range(std::size_t{0}, lines.size()));
    auto fewer = lines;
    fewer.erase(fewer.begin() + static_cast<std::ptrdiff_t>(at));
    CAPTURE(at);
    // Also an answer without a series, of which no data tell.
    CHECK_FALSE(parse(joined(fewer)).has_value());
  }
  SECTION("a data line twice") {
    const std::size_t at = GENERATE_COPY(range(first_data, lines.size()));
    auto more = lines;
    more.insert(more.begin() + static_cast<std::ptrdiff_t>(at), lines.at(at));
    CHECK(damage_of(parse(joined(more))) ==
          Damage{.code = ParseErrc::wrong_order, .line = at + 2});
  }
  SECTION("two data lines exchanged") {
    const std::size_t at = GENERATE_COPY(range(first_data, lines.size() - 1));
    auto other = lines;
    std::swap(other.at(at), other.at(at + 1));
    CHECK(damage_of(parse(joined(other))) ==
          Damage{.code = ParseErrc::wrong_order, .line = at + 1});
  }
  SECTION("an axis after the data") {
    auto other = lines;
    other.push_back(lines.at(first_axis));
    CHECK(damage_of(parse(joined(other))) ==
          Damage{.code = ParseErrc::wrong_order, .line = lines.size() + 1});
  }
  SECTION("an answer after the axes") {
    auto other = lines;
    std::swap(other.at(first_axis - 1), other.at(first_axis));
    CHECK(damage_of(parse(joined(other))) ==
          Damage{.code = ParseErrc::count_mismatch, .line = first_axis});
  }
  SECTION("one more answer after the axes") {
    auto other = lines;
    other.insert(other.begin() + static_cast<std::ptrdiff_t>(first_axis) + 1,
                 lines.at(first_axis - 1));
    CHECK(damage_of(parse(joined(other))) ==
          Damage{.code = ParseErrc::wrong_order, .line = first_axis + 2});
  }
  SECTION("an empty line") {
    const std::size_t at =
        GENERATE_COPY(range(std::size_t{1}, lines.size() + 1));
    auto more = lines;
    more.insert(more.begin() + static_cast<std::ptrdiff_t>(at), "");
    CHECK(damage_of(parse(joined(more))) ==
          Damage{.code = ParseErrc::not_json, .line = at + 1});
  }
  SECTION("a line with a byte order mark") {
    const std::size_t at = GENERATE_COPY(range(std::size_t{1}, lines.size()));
    auto other = lines;
    other.at(at).insert(0, "\xEF\xBB\xBF");
    CHECK(damage_of(parse(joined(other))) ==
          Damage{.code = ParseErrc::not_json, .line = at + 1});
    other.front().insert(0, "\xEF\xBB\xBF");
    CHECK(refusal_of(parse(joined(other))) == FormatErrc::not_this_format);
  }
  SECTION("two lines in one") {
    auto other = lines;
    other.at(first_axis) = R"({"axis":[],"series":{}})";
    CHECK(damage_of(parse(joined(other))) ==
          Damage{.code = ParseErrc::bad_member, .line = first_axis + 1});
  }
}

TEST_CASE("a value that no session has", "[io][session]") {
  struct Case {
    std::string_view from;
    std::string_view to;
    ParseErrc code;
  };
  using enum ParseErrc;
  const Case c = GENERATE(
      // Places that are not there.
      Case{R"("of":"model_minus_observed","layer":0)",
           R"("of":"model_minus_observed","layer":3)", out_of_range},
      Case{R"("of":"model_minus_observed","layer":0)",
           R"("of":"model_minus_observed","layer":2)", out_of_range},
      Case{R"("of":"model_minus_observed","layer":0)",
           R"("of":"observed","layer":0)", bad_member},
      Case{R"("station":{"layer":1,"station":1})",
           R"("station":{"layer":1,"station":2})", out_of_range},
      Case{R"("station":{"layer":1,"station":1})",
           R"("station":{"layer":-1,"station":1})", out_of_range},
      Case{R"("station":{"layer":1,"station":1})",
           R"("station":{"layer":1.5,"station":1})", bad_member},
      Case{R"("station":{"layer":1,"station":1})",
           R"("station":{"layer":2,"station":0})", out_of_range},
      Case{R"({"layer":1,"station":0,"with":null})",
           R"({"layer":1,"station":9,"with":null})", out_of_range},
      // A pair twice, with itself and with a run.
      Case{R"({"layer":1,"station":0,"with":null})",
           R"({"layer":0,"station":0,"with":null})", bad_member},
      Case{R"({"layer":1,"station":0,"with":null})",
           R"({"layer":1,"station":0,"with":{"layer":1,"station":0}})",
           bad_member},
      Case{R"({"layer":1,"station":0,"with":null})",
           R"({"layer":1,"station":0,"with":{"layer":0,"station":0}})",
           bad_member},
      Case{R"("highlighted":2)", R"("highlighted":1)", out_of_range},
      Case{R"("highlighted":2)", R"("highlighted":6)", out_of_range},
      Case{R"({"slot":3,)", R"({"slot":6,)", out_of_range},
      Case{R"({"slot":3,)", R"({"slot":2,)", bad_member},
      Case{
          R"("station":{"network":"ndbc","id":"42040","column":"wave_height"}})"
          R"(,{"slot":4)",
          R"("station":{"network":"usgs","id":"USGS-07374000"}},{"slot":4)",
          bad_member},
      // Instants that the range was not.
      Case{R"("at":{"from":1790812800000,"to":1790816400000},"highlighted")",
           R"("at":{"from":1790812800000,"to":1790816400001},"highlighted")",
           bad_member},
      Case{R"("at":{"from":1790812800000,"to":1790816400000},"fetched":)"
           R"(1790816460000,"name":"Grand Isle")",
           R"("at":{"from":1790812800001,"to":1790816400001},"fetched":)"
           R"(1790816460000,"name":"Grand Isle")",
           bad_member},
      Case{R"("layer":0,"station":0,"column":0,"axis":0)",
           R"("layer":0,"station":0,"column":0,"axis":2)", out_of_range},
      Case{R"("layer":0,"station":0,"column":0,"axis":0)",
           R"("layer":0,"station":0,"column":3,"axis":0)", out_of_range},
      Case{R"("layer":0,"station":0,"column":0,"axis":0)",
           R"("layer":3,"station":0,"column":0,"axis":0)", out_of_range},
      Case{R"("layer":0,"station":0,"column":1,"axis":0)",
           R"("layer":0,"station":0,"column":1,"axis":1)", count_mismatch},
      Case{R"({"answer":1,"column":0,"axis":0)",
           R"({"answer":2,"column":0,"axis":0)", out_of_range},
      // Numbers.
      Case{R"("zoom":7.5)", R"("zoom":1e400)", out_of_range},
      Case{R"("zoom":7.5)", R"("zoom":NaN)", not_json},
      Case{R"("zoom":7.5)", R"("zoom":"7.5")", bad_member},
      Case{R"("camera":{"lat":29.5)", R"("camera":{"lat":91)", out_of_range},
      // A shift has all of its members, and none of another.
      Case{R"("from":"NAVD88","onto":"MSL")", R"("onto":"MSL")", bad_member},
      Case{R"("from":"NAVD88","onto":"MSL")", R"("from":"NAVD88")", bad_member},
      Case{R"({"raise_m":-0.5})", R"({"raise_m":-0.5,"from":"MSL"})",
           bad_member},
      Case{R"({"add":273.15})", R"({"add":273.15,"from":"MSL"})", bad_member},
      Case{R"("time_shift_ms":-21600000)", R"("time_shift_ms":1e3)",
           bad_member},
      Case{R"("time_shift_ms":-21600000)",
           R"("time_shift_ms":9223372036854775807)", out_of_range},
      Case{R"("tolerance_m":1000)", R"("tolerance_m":0)", out_of_range},
      Case{R"("tolerance_m":1000)", R"("tolerance_m":10001)", out_of_range},
      Case{R"("tolerance_m":1000)", R"("tolerance_m":12.5)", bad_member},
      Case{R"("epsg":26915},"network":"noaa_coops"},{"id":"b","name":"",)"
           R"("lon":-90.25,"lat":29.5}]}},{"name":"Gauges")",
           R"("epsg":0},"network":"noaa_coops"},{"id":"b","name":"",)"
           R"("lon":-90.25,"lat":29.5}]}},{"name":"Gauges")",
           out_of_range},
      Case{R"([-90,29,1.5,3.25,3])", R"([-90,29,1.5,3.25])", bad_member},
      Case{R"([-90,29,1.5,3.25,3])", R"([-90,29,1.5,null,3])", bad_member},
      Case{R"([-90,29,1.5,3.25,3])", R"([-181,29,1.5,3.25,3])", out_of_range},
      Case{R"([-90,29,1.5,3.25,3])", R"([-90,29,1e30,3.25,3])", out_of_range},
      Case{R"("rgb":[0,128,255])", R"("rgb":[0,128,256])", out_of_range},
      Case{R"("rgb":[0,128,255])", R"("rgb":[0,128])", bad_member},
      Case{R"("rgb":[0,128,255])", R"("rgb":[0,128,255,1])", too_large},
      Case{R"("rgb":[0,128,255])", R"("rgb":[0,128,255],"slot":1)", bad_member},
      Case{R"("band":2)", R"("band":4)", out_of_range},
      // Times.
      Case{R"([1790812800000,360000,3],)", R"([1790812800000,0,3],)",
           out_of_range},
      Case{R"([1790812800000,360000,3],)", R"([1790812800000,360000,0],)",
           out_of_range},
      Case{R"([1790812800000,360000,3],)", R"([1790812800000,360000,2],)",
           count_mismatch},
      Case{R"([1790812800000,360000,3],)", R"([1790812800000,360000],)",
           bad_member},
      Case{R"([1790812800000,360000,3],)", R"([1790812800000,1800000,3],)",
           out_of_range},
      Case{R"([1790812800000,360000,3],)", R"([9007199254740991,360000,3],)",
           out_of_range},
      Case{R"([1790812800000,360000,3],)",
           R"([1790812800000,18014398509481982,3],)", out_of_range},
      Case{R"("window":{"from":1790813100000)",
           R"("window":{"from":1890813100000)", out_of_range},
      Case{R"("saved":"2026-10-01T00:00:00Z")", R"("saved":"yesterday")",
           bad_date},
      Case{R"({"latest_ms":3888000000})", R"({"latest_ms":0})", out_of_range},
      Case{R"({"latest_ms":3888000000})",
           R"({"latest_ms":3888000000,"from":0})", bad_member},
      // Words and text.
      Case{R"("parameter":"00065","sublocation":"Lock","datum_by":"user"}},)",
           R"("parameter":"65","sublocation":"Lock","datum_by":"user"}},)",
           bad_member},
      // An answer has what was asked, and only a USGS site has series.
      Case{R"("parameter":"00065","sublocation":"Lock"},"at")",
           R"("parameter":"00065","sublocation":"Lock","datum_by":"run"},"at")",
           bad_member},
      Case{R"("id":"USGS-07374000","parameter":"00065","sublocation":"Lock"},)",
           R"("id":"USGS-07374000"},)", bad_member},
      Case{R"("name":"Buoy",)", R"("name":"Buoy","site":[],)", bad_member},
      Case{R"("answers":3)", R"("answers":1001)", too_large},
      Case{R"("answers":3)", R"("answers":-1)", out_of_range},
      Case{R"("source":"gauges.imeds")",
           R"("source":"/data/run3/gauges.imeds")", bad_member},
      Case{R"("source":"gauges.imeds")", R"("source":"C:\\gauges.imeds")",
           bad_member},
      Case{R"("name":"Gauges")", "\"name\":\"Ga\xFFuges\"", not_json},
      Case{R"("name":"Gauges")", R"("name":"Gau\u0000ges")", bad_member},
      Case{R"("name":"Gauges")", R"("name":null)", bad_member},
      Case{R"("some_later_one":true)", R"("some_later_one":1)", bad_member},
      // Values.
      Case{R"("value":[-0.0,5e-324,null,null],"dry":[[2,1]]}})"
           "\n"
           R"({"series":{"layer":0,"station":0,"column":1)",
           R"("value":[-0.0,5e-324,null,null],"dry":[[1,1]]}})"
           "\n"
           R"({"series":{"layer":0,"station":0,"column":1)",
           bad_member},
      Case{R"("value":[-0.0,5e-324,null,null],"dry":[[2,1]]}})"
           "\n"
           R"({"series":{"layer":0,"station":0,"column":1)",
           R"("value":[-0.0,5e-324,null,null],"dry":[[2]]}})"
           "\n"
           R"({"series":{"layer":0,"station":0,"column":1)",
           bad_member},
      Case{R"("value":[-0.0,5e-324,null,null],"dry":[[2,1]]}})"
           "\n"
           R"({"series":{"layer":0,"station":0,"column":1)",
           R"("value":[-0.0,5e-324,null,null],"dry":[[2,0]]}})"
           "\n"
           R"({"series":{"layer":0,"station":0,"column":1)",
           out_of_range},
      Case{R"("value":[-0.0,5e-324,null,null],"dry":[[2,1]]}})"
           "\n"
           R"({"series":{"layer":0,"station":0,"column":1)",
           R"("value":[-0.0,5e-324,null,null],"dry":[[2,3]]}})"
           "\n"
           R"({"series":{"layer":0,"station":0,"column":1)",
           out_of_range},
      Case{R"("value":[-0.0,5e-324,null,null],"dry":[[2,1]]}})"
           "\n"
           R"({"series":{"layer":0,"station":0,"column":1)",
           R"("value":[-0.0,5e-324,null,null],"dry":[[4,1]]}})"
           "\n"
           R"({"series":{"layer":0,"station":0,"column":1)",
           out_of_range},
      Case{R"("value":[-0.0,5e-324,null,null],"dry":[[2,1]]}})"
           "\n"
           R"({"series":{"layer":0,"station":0,"column":1)",
           R"("value":[-0.0,5e-324,null,null],"dry":[[2,2],[3,1]]}})"
           "\n"
           R"({"series":{"layer":0,"station":0,"column":1)",
           out_of_range},
      Case{R"("value":[-0.0,5e-324,null,null],"dry":[[2,1]]}})"
           "\n"
           R"({"series":{"layer":0,"station":0,"column":1)",
           R"("value":[-0.0,5e-324,null,null],"dry":[[3,1],[2,1]]}})"
           "\n"
           R"({"series":{"layer":0,"station":0,"column":1)",
           out_of_range},
      Case{R"("value":[-0.0,5e-324,null,null],"dry":[[2,1]]}})"
           "\n"
           R"({"series":{"layer":0,"station":0,"column":1)",
           R"("value":[-0.0,5e-324,null,null],"dry":[2,1]}})"
           "\n"
           R"({"series":{"layer":0,"station":0,"column":1)",
           bad_member},
      Case{R"("value":[-0.0,5e-324,null,null],"dry":[[2,1]]}})"
           "\n"
           R"({"series":{"layer":0,"station":0,"column":1)",
           R"("value":[-0.0,5e-324,null,null],"dry":[]}})"
           "\n"
           R"({"series":{"layer":0,"station":0,"column":1)",
           bad_member},
      Case{R"("value":[-0.0,5e-324,null,null],"dry":[[2,1]]}})"
           "\n"
           R"({"series":{"layer":0,"station":0,"column":1)",
           R"("value":[-0.0,5e-324,null,null],"dry":null}})"
           "\n"
           R"({"series":{"layer":0,"station":0,"column":1)",
           bad_member});
  CAPTURE(c.from, c.to);
  const auto read = parse(with(written(make::full()), c.from, c.to));
  CHECK(must(damage_of(read)).code == c.code);
  // Newer or not: it is damage, no news.
  CHECK_FALSE(
      parse(as_version(with(written(make::full()), c.from, c.to), "1.1"))
          .has_value());
}

TEST_CASE("a selected mark must be there", "[io][session]") {
  SessionFile session = make::full();
  session.view.selected = io::LayerMark{.layer = io::LayerIndex{2}, .mark = 1};
  const std::string text = written(session);
  // Where the marks are, since none is known before.
  const auto lines = lines_of(text);
  const auto marks = std::ranges::find_if(
      lines, [](const std::string& l) { return l.starts_with(R"({"marks")"); });
  CHECK(damage_of(parse(with(text, R"("selected":{"layer":2,"mark":1})",
                             R"("selected":{"layer":2,"mark":2})"))) ==
        Damage{.code = ParseErrc::out_of_range,
               .line = static_cast<std::size_t>(marks - lines.begin()) + 1});
  CHECK(damage_of(parse(with(text, R"("selected":{"layer":2,"mark":1})",
                             R"("selected":{"layer":0,"mark":1})"))) ==
        Damage{.code = ParseErrc::out_of_range, .line = 2});
}

TEST_CASE("two stations of one id", "[io][session]") {
  const auto read = parse(
      with_first(written(make::full()), R"({"id":"b")", R"({"id":"8761724")"));
  REQUIRE_FALSE(read.has_value());
  CHECK(refusal_of(read) == FormatErrc::duplicate_station_id);
}

TEST_CASE("a member that must be there", "[io][session]") {
  const std::string_view member = GENERATE(
      R"("application":"5.0.0",)", R"("zone":"America/Chicago")",
      R"("types":{"noaa_coops":false,"some_later_one":true},)",
      R"("role":"observations",)", R"("shown":true,)", R"("comparing":true)",
      R"("intercept":"through_zero",)", R"(,"answers":3)", R"(,"onto":"MSL")",
      R"("from":"NAVD88",)", R"("fetched":1790816460000,)");
  CAPTURE(member);
  // Without it, and without a comma that is left over.
  std::string text = with_first(written(make::full()), member, "");
  if (const auto left = text.find(",}"); left != std::string::npos) {
    text.erase(left, 1);
  }
  CHECK(must(damage_of(parse(text))).code == ParseErrc::bad_member);
}

// ---- hostile sizes -------------------------------------------------------

TEST_CASE("a gzip bomb ends at the limit of its line", "[io][session]") {
  const auto lines = lines_of(written(make::smallest()));
  SECTION("line 1") {
    CHECK(refusal_of(parse(mov::test::gzip_of(std::string(8'000'000, ' ')))) ==
          FormatErrc::not_this_format);
  }
  SECTION("line 2") {
    CHECK(damage_of(parse(mov::test::gzip_of(
              lines.at(0) + "\n" +
              std::string(limits::header_line_bytes + 1, ' ')))) ==
          Damage{.code = ParseErrc::too_large, .line = 2});
  }
}

TEST_CASE("times are counted before they are made", "[io][session]") {
  auto lines = lines_of(written(make::smallest()));
  SECTION("one axis of too many") {
    lines.emplace_back(R"({"axis":[[0,1,4194304],[5000000,1,1]]})");
    CHECK(damage_of(parse(joined(lines))) ==
          Damage{.code = ParseErrc::too_large, .line = 3});
  }
  SECTION("a count past the limit") {
    lines.emplace_back(R"({"axis":[[0,1,4194305]]})");
    CHECK(damage_of(parse(joined(lines))) ==
          Damage{.code = ParseErrc::out_of_range, .line = 3});
  }
  SECTION("axes that are too much together") {
    // 64 bytes an axis and 8 a time: the third is over 4 MB.
    std::ranges::fill_n(std::back_inserter(lines), 3,
                        R"({"axis":[[0,1,200000]]})");
    const io::ReadContext ctx{.limits = {.max_result_bytes = 4'000'000}};
    CHECK(damage_of(parse(joined(lines), ctx)) ==
          Damage{.code = ParseErrc::too_large, .line = 5});
    CHECK(parse(joined(lines)).has_value());
  }
}

TEST_CASE("what is read is what a session takes", "[io][session]") {
  // The reader counts as the writer does, but for the answers' own text.
  SessionFile session = make::full();
  session.answers.clear();
  session.work.compare = std::nullopt;
  session.view.compare = std::nullopt;
  const auto load = std::ranges::fold_left(
      session.work.layers, std::uint64_t{0},
      [](std::uint64_t sum, const io::SessionLayer& layer) {
        return sum +
               std::visit(core::Overloaded{[](const io::SessionStations& s) {
                                             return io::session_load(*s.table);
                                           },
                                           [](const io::SessionMarks& m) {
                                             return io::session_load(*m.marks);
                                           }},
                          layer.data);
      });
  // Per table: an axis of four times and one of none, and six series of 12
  // values together; and two marks.
  CHECK(load == (2 * ((2 * 64) + (4 * 8) + (6 * 64) + (12 * 16))) + (2 * 48));
  const std::string text = written(session);
  const auto within = [&text](std::uint64_t bytes) {
    return parse(text, {.limits = {.max_result_bytes = bytes}}).has_value();
  };
  CHECK(within(load));
  CHECK_FALSE(within(load - 1));
}

// Three stations: two of the empty axis, and the last with these times.
TEST_CASE("an axis of too much is said with its first station",
          "[io][session]") {
  const auto refusal = [](std::size_t count, auto ms) {
    auto times = core::to_vector(std::views::iota(std::size_t{0}, count) |
                                 std::views::transform([ms](std::size_t i) {
                                   return core::Time{std::chrono::milliseconds{
                                       ms(static_cast<std::int64_t>(i))}};
                                 }));
    const auto row = [](std::string_view id, std::size_t axis) {
      return core::StationRow{.station = make::file_station(id, ""),
                              .axis = axis};
    };
    SessionFile session = make::smallest();
    session.work.layers = {make::station_layer(
        "a",
        core::StationTable::make(
            {core::Variable{.meta = make::meta(core::Quantity::water_level),
                            .per_station = {{}, {}, core::Column(count)}}},
            {{}, std::move(times)}, {row("1", 0), row("2", 0), row("3", 1)})
            .value())};
    return io::check_session(session);
  };
  const auto too_much = [](std::string_view subject) {
    return std::unexpected{io::FormatError{.code = FormatErrc::over_limit,
                                           .subject = std::string{subject},
                                           .index = 2}};
  };
  CHECK(refusal(limits::values + 1, [](std::int64_t i) { return i; }) ==
        too_much("values"));
  // No three of the squares are a step apart: a run for each two.
  CHECK(refusal((2 * limits::axis_runs) + 1,
                [](std::int64_t i) { return i * i; }) == too_much("axis runs"));
}

TEST_CASE("a session of too much is not written, nor read", "[io][session]") {
  SessionFile session = make::smallest();
  const auto over = [&session] {
    const auto text = io::format_session(session);
    REQUIRE_FALSE(text.has_value());
    CHECK(text.error().code == FormatErrc::over_limit);
    CHECK(io::check_session(session) == std::unexpected{text.error()});
    return text.error().subject;
  };
  SECTION("layers") {
    session.work.layers.assign(limits::layers, make::mark_layer("m"));
    std::string text = written(session);
    CHECK(parse(text).has_value());
    session.work.layers.push_back(make::mark_layer("m"));
    CHECK(over() == "layers");
    text = with_first(text, R"("layers":[)", R"("layers":[{"name":"m"},)");
    CHECK(damage_of(parse(text)) ==
          Damage{.code = ParseErrc::too_large, .line = 2});
  }
  SECTION("types") {
    for (const std::size_t i :
         std::views::iota(std::size_t{0}, limits::shown_types)) {
      session.work.types.emplace(std::format("t{}", i), true);
    }
    const std::string text = written(session);
    CHECK(parse(text).has_value());
    session.work.types.emplace("one more", true);
    CHECK(over() == "types");
    CHECK(damage_of(parse(
              with(text, R"("types":{)", R"("types":{"one more":true,)"))) ==
          Damage{.code = ParseErrc::too_large, .line = 2});
  }
  SECTION("text") {
    session.display.zone = make::text(std::string(limits::string_bytes, 'z'));
    const std::string text = written(session);
    CHECK(parse(text).has_value());
    CHECK(damage_of(parse(with(text, R"("zone":")", R"("zone":"y)"))) ==
          Damage{.code = ParseErrc::too_large, .line = 2});
    session.display.zone =
        make::text(std::string(limits::string_bytes + 1, 'z'));
    CHECK(over() == "zone");
  }
  SECTION("columns, and none") {
    const auto of = [](std::size_t columns) {
      return core::StationTable::make(
                 core::to_vector(std::views::iota(std::size_t{0}, columns) |
                                 std::views::transform([](std::size_t i) {
                                   return core::Variable{
                                       .meta = make::meta(
                                           must(core::GenericQuantity::parse(
                                               {.token = std::format("q{}", i),
                                                .standard_name = ""}))),
                                       .per_station = {}};
                                 })),
                 {}, {})
          .value();
    };
    session.work.layers = {make::station_layer("a", of(limits::columns))};
    const auto read = parse(written(session));
    REQUIRE(read.has_value());
    CHECK(read->value == session);
    session.work.layers = {make::station_layer("a", of(limits::columns + 1))};
    CHECK(over() == "columns");
    session.work.layers = {make::station_layer("a", of(0))};
    CHECK(io::check_session(session).error().code == FormatErrc::bad_option);
  }
  SECTION("answers") {
    session.answers.assign(limits::answers, make::full().answers.at(2));
    const std::string text = written(session);
    CHECK(parse(text).has_value());
    CHECK(
        damage_of(parse(text + lines_of(text).back() + "\n")) ==
        Damage{.code = ParseErrc::count_mismatch, .line = limits::answers + 3});
    session.answers.push_back(session.answers.front());
    CHECK(over() == "answers");
  }
  SECTION("pairs") {
    // The count is said before that the stations are not there.
    session.work.layers = {make::station_layer("a", make::table())};
    for (const std::size_t i :
         std::views::iota(std::size_t{0}, limits::manual_pairs + 1)) {
      session.work.pairing.manual.emplace(make::place(0, i), std::nullopt);
    }
    CHECK(over() == "pairs");
  }
}

// ---- what the writer refuses ---------------------------------------------

TEST_CASE("what no reader gives is not written", "[io][session]") {
  using Change = void (*)(SessionFile&);
  struct Case {
    std::string_view what;
    Change change;
    FormatErrc code;
  };
  using enum FormatErrc;
  constexpr double nan = std::numeric_limits<double>::quiet_NaN();
  const Case c = GENERATE(
      Case{"zoom", [](SessionFile& s) { s.view.camera.zoom = nan; },
           bad_option},
      Case{"tolerance", [](SessionFile& s) { s.work.pairing.tolerance = 0; },
           bad_option},
      Case{"tolerance",
           [](SessionFile& s) { s.work.pairing.tolerance = 10'001; },
           bad_option},
      Case{"source",
           [](SessionFile& s) {
             s.work.layers.at(0).source = make::text("/data/run3/fort.61.nc");
           },
           bad_option},
      Case{"source",
           [](SessionFile& s) {
             s.work.layers.at(0).source = make::text(R"(C:\fort.61.nc)");
           },
           bad_option},
      Case{"kind",
           [](SessionFile& s) {
             std::get<io::SessionStations>(s.work.layers.at(0).data).kind =
                 io::FileType::hwm_csv;
           },
           bad_option},
      Case{"settings",
           [](SessionFile& s) {
             auto& data =
                 std::get<io::SessionStations>(s.work.layers.at(0).data);
             data.settings =
                 core::SeriesSettings::as_read(data.table->schema().first(1));
           },
           bad_option},
      Case{"settings",
           [](SessionFile& s) {
             // Of a table with other columns.
             auto& data =
                 std::get<io::SessionStations>(s.work.layers.at(0).data);
             std::vector schema(data.table->schema().begin(),
                                data.table->schema().end());
             std::ranges::reverse(schema);
             core::SeriesSettings::Fields fields = data.settings.fields();
             std::ranges::reverse(fields.columns);
             data.settings =
                 core::SeriesSettings::make(schema, std::move(fields)).value();
           },
           bad_option},
      Case{"unit",
           [](SessionFile& s) {
             auto& data =
                 std::get<io::SessionStations>(s.work.layers.at(0).data);
             core::ColumnSettings stated{
                 .stated = {.unit = core::parse_unit(
                                std::string(limits::string_bytes + 1, 'u'))}};
             data.settings = make::settings_of(
                 *data.table, {.columns = {{}, {}, std::move(stated)}});
           },
           over_limit},
      Case{"station",
           [](SessionFile& s) {
             s.work.pairing.manual.emplace(make::place(0, 2), std::nullopt);
           },
           bad_option},
      Case{"pair",
           [](SessionFile& s) {
             s.work.pairing.manual[make::place(1, 0)] = make::place(1, 0);
           },
           bad_option},
      Case{"pair",
           [](SessionFile& s) {
             s.work.pairing.manual[make::place(1, 0)] = make::place(0, 0);
           },
           bad_option},
      Case{"run",
           [](SessionFile& s) {
             s.work.pairing.against_tide = {io::LayerIndex{1}};
           },
           bad_option},
      Case{"run",
           [](SessionFile& s) {
             s.work.pairing.against_tide = {io::LayerIndex{3}};
           },
           bad_option},
      Case{"members",
           [](SessionFile& s) {
             compare_in(s).members = {};
             look_in(s).highlighted = std::nullopt;
           },
           bad_option},
      Case{"members",
           [](SessionFile& s) {
             // The same station, though something else is asked of it.
             compare_in(s).members.at(1) = io::ComparedStation{
                 .station =
                     io::UsgsStation{
                         .id = make::id<core::provider::Usgs>("USGS-07374000")},
                 .shown = true};
           },
           bad_option},
      Case{"measure",
           [](SessionFile& s) {
             compare_in(s).measure =
                 io::ModelMeasure{.layer = io::LayerIndex{2}};
           },
           bad_option},
      Case{"compare", [](SessionFile& s) { s.view.compare = std::nullopt; },
           bad_option},
      Case{"compare", [](SessionFile& s) { s.work.compare = std::nullopt; },
           bad_option},
      Case{"compare range",
           [](SessionFile& s) { look_in(s).at = make::minutes(0, 61); },
           bad_option},
      Case{"highlighted", [](SessionFile& s) { look_in(s).highlighted = 1; },
           bad_option},
      Case{"highlighted", [](SessionFile& s) { look_in(s).highlighted = 6; },
           bad_option},
      Case{"mark",
           [](SessionFile& s) {
             s.view.selected =
                 io::LayerMark{.layer = io::LayerIndex{2}, .mark = 2};
           },
           bad_option},
      Case{"mark",
           [](SessionFile& s) {
             s.view.selected =
                 io::LayerMark{.layer = io::LayerIndex{0}, .mark = 0};
           },
           bad_option},
      Case{"marks",
           [](SessionFile& s) {
             auto marks = make::marks();
             marks.at(0).ground = make::meters(nan);
             std::get<io::SessionMarks>(s.work.layers.at(2).data).marks =
                 core::Shared<std::vector<core::HighWaterMark>>{
                     std::move(marks)};
           },
           bad_option},
      Case{"window",
           [](SessionFile& s) {
             s.view.window =
                 core::TimeRange::make(core::Time::min(), core::Time::max())
                     .value();
           },
           time_out_of_range},
      Case{"range",
           [](SessionFile& s) {
             s.view.range = make::latest(std::chrono::milliseconds::max());
           },
           time_out_of_range},
      Case{"saved",
           [](SessionFile& s) { s.saved += std::chrono::years{10'000}; },
           time_out_of_range});
  CAPTURE(c.what);
  SessionFile session = make::full();
  c.change(session);
  const auto checked = io::check_session(session);
  REQUIRE_FALSE(checked.has_value());
  CHECK(checked.error().code == c.code);
  CHECK(checked.error().subject == c.what);
}

TEST_CASE("a save that is stopped leaves the file as it was", "[io][session]") {
  const mov::test::ScratchDir dir;
  const auto path = dir / "ike.movs";
  REQUIRE(io::write_session(path, make::smallest()).has_value());
  const std::string before = mov::test::read_bytes(path);

  // Stopped at each poll in turn, until the save gets to its end.
  std::size_t stops = 0;
  while (true) {
    std::size_t polls = 0;
    const auto saved = io::write_session(
        path, make::full(),
        core::StopToken{[&polls, stops] { return polls++ >= stops; }});
    if (saved) {
      break;
    }
    REQUIRE(std::holds_alternative<core::Cancelled>(saved.error()));
    REQUIRE(mov::test::read_bytes(path) == before);
    REQUIRE(std::ranges::distance(
                std::filesystem::directory_iterator{dir.path()}) == 1);
    ++stops;
  }
  // At least once a line.
  CHECK(stops >= lines_of(written(make::full())).size());
  const auto read = io::read_session(path, {});
  REQUIRE(read.has_value());
  CHECK(read->value == make::full());
}

TEST_CASE("a read that is stopped", "[io][session]") {
  const std::string text = mov::test::gzip_of(written(make::full()));
  const auto read = parse(text, {.stop = core::StopToken{[] { return true; }}});
  REQUIRE_FALSE(read.has_value());
  CHECK(std::holds_alternative<core::Cancelled>(read.error()));
}

TEST_CASE("a session that cannot be opened or written", "[io][session]") {
  const mov::test::ScratchDir dir;
  const auto none = io::read_session(dir / "none.movs", {});
  REQUIRE_FALSE(none.has_value());
  CHECK(std::holds_alternative<io::FileError>(none.error()));
  const auto nowhere =
      io::write_session(dir / "no/such/folder.movs", make::smallest());
  REQUIRE_FALSE(nowhere.has_value());
  CHECK(std::holds_alternative<io::FileError>(nowhere.error()));

  SECTION("a refused one writes nothing") {
    SessionFile session = make::smallest();
    session.view.camera.zoom = std::numeric_limits<double>::infinity();
    const auto path = dir / "refused.movs";
    const auto refused = io::write_session(path, session);
    REQUIRE_FALSE(refused.has_value());
    CHECK(std::get<io::FormatError>(refused.error()).code ==
          FormatErrc::bad_option);
    CHECK_FALSE(std::filesystem::exists(path));
  }
}
