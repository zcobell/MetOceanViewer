// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// Exporting a comparison (mov/app/export_source.hpp, mov/app/export.hpp;
// docs/chart-design.md §6.4, §7.4): what a snapshot holds of each member in
// each state, the files, the members that they leave out, and what an image
// says.

#include <QObject>
#include <QString>
#include <QStringList>
#include <QThreadPool>
#include <QUrl>
#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <chrono>
#include <cstddef>
#include <functional>
#include <iterator>
#include <optional>
#include <ranges>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include "catalog_test_support.hpp"
#include "compare_data_rig.hpp"
#include "export_test_support.hpp"
#include "mov/app/chart.hpp"
#include "mov/app/chart_page.hpp"
#include "mov/app/chart_surface.hpp"
#include "mov/app/compare_chart_feed.hpp"
#include "mov/app/compare_set.hpp"
#include "mov/app/details.hpp"
#include "mov/app/export.hpp"
#include "mov/app/export_source.hpp"
#include "mov/app/file_saver.hpp"
#include "mov/app/netcdf_queue.hpp"
#include "mov/app/notification_list_model.hpp"
#include "mov/app/toast.hpp"
#include "mov/core/geo.hpp"
#include "mov/core/quantity.hpp"
#include "mov/core/series_ops.hpp"
#include "mov/core/station_table.hpp"
#include "mov/core/timeseries.hpp"
#include "mov/io/csv_export.hpp"
#include "mov/io/series_table.hpp"
#include "mov/io/station_netcdf.hpp"
#include "mov/test/global_pool.hpp"
#include "mov/test/must.hpp"
#include "mov/test/providers/fake_transport.hpp"
#include "mov/test/providers/provider_test_support.hpp"
#include "mov/test/providers/station_answers.hpp"
#include "mov/test/qt_drive.hpp"
#include "mov/test/scratch_dir.hpp"
#include "mov/test/time_range_strings.hpp"
#include "mov/view/compare.hpp"
#include "mov/view/export.hpp"
#include "mov/view/query_state.hpp"
#include "mov/view/station_ref.hpp"

namespace {

using mov::app::Export;
using mov::app::MemberId;
using mov::app::NotificationListModel;
using mov::app::Toast;
using mov::test::must;
using mov::test::read_bytes;
using mov::test::ScratchDir;
using mov::test::app::Coops;
using mov::test::app::Ndbc;
using mov::test::app::pensacola;
using mov::test::app::project_station;
using mov::test::app::ref;
using mov::test::app::river;
using mov::test::app::url_of;
using mov::test::providers::any_buoy;
using mov::test::providers::bytes_of;
using mov::test::providers::FakeTransport;
using mov::test::providers::HttpRequest;
using mov::test::providers::is_coops;
using mov::test::providers::json;
using mov::view::Measure;
using mov::view::NotReady;
using mov::view::SeriesMeasure;
using Scope = Export::Scope;
using Format = Export::Format;
using Series = Export::Series;
using Range = Export::Range;
namespace app = mov::app;
namespace core = mov::core;
namespace io = mov::io;
namespace view = mov::view;
using namespace std::chrono_literals;
using Why = std::variant<NotReady, view::NoSamples>;

const auto buoy = [](int n) { return ref<Ndbc>(std::to_string(42000 + n)); };

/// The compared stations with their chart, and an Export of it.
struct Rig : mov::test::app::CompareDataRig {
  explicit Rig(FakeTransport::Script script = any_buoy)
      : CompareDataRig{std::move(script)} {}

  [[nodiscard]] app::StationSources stations() const {
    return {.catalogs = layers, .projects = projects};
  }
  [[nodiscard]] app::CompareSources sources() const {
    return {.set = set, .data = *compare, .feed = feed};
  }
  [[nodiscard]] view::CompareSnapshot snapshot() const {
    return compare_snapshot(sources(), stations());
  }
  /// Why the member in slot `i` has no series.
  [[nodiscard]] Why why(std::size_t i) const {
    const view::CompareSnapshot taken = snapshot();
    const view::CompareMember member = must(taken.members.at(i));
    REQUIRE(std::holds_alternative<view::WaitingMember>(member.state));
    return std::get<view::WaitingMember>(member.state).why;
  }
  [[nodiscard]] QString refusal(Format format) const {
    return exporter.refusal(Scope::Compare, format, Series::Shown,
                            Range::Whole);
  }
  [[nodiscard]] QStringList left_out(Format format) const {
    return exporter.leftOut(Scope::Compare, format, Series::Shown,
                            Range::Whole);
  }
  /// Exports the comparison, and gives the file back.
  [[nodiscard]] std::string written(Format format,
                                    Series series = Series::Shown,
                                    Range range = Range::Whole) {
    REQUIRE(
        not exporter.propose(Scope::Compare, format, series, range).isEmpty());
    saver.saveTo(url_of(dir / "target"));
    REQUIRE(mov::test::drive_until([this] { return not saver.busy(); }, 60s));
    REQUIRE(toasts.data(toasts.index(0), NotificationListModel::KindRole)
                .value<Toast::Kind>() == Toast::Kind::success);
    return read_bytes(dir / "target");
  }
  /// What an image of the comparison says.
  [[nodiscard]] app::PictureWords words() const {
    return compare_source(sources(), stations()).words();
  }

  ScratchDir dir;
  NotificationListModel toasts{time};
  app::CompareChartFeed feed{{.set = set,
                              .data = *compare,
                              .display = display,
                              .stations = stations(),
                              .pairs = pairs},
                             time,
                             time};
  mov::test::app::FakePage page;
  app::NetcdfQueue queue;
  QThreadPool image_pool;
  app::FileSaver saver{app::FileSaverServices{.netcdf = queue,
                                              .image_pool = image_pool,
                                              .toasts = toasts,
                                              .clock = time,
                                              .timers = time}};
  Export exporter{
      app::ExportServices{.station = station_source(details, stations()),
                          .compare = compare_source(sources(), stations()),
                          .chart_page = page.source(),
                          .clock = time,
                          .saver = saver}};
};

/// The rows of `csv` of station `id`, and those of them that end in `end`.
[[nodiscard]] std::pair<int, int> rows_of(const std::string& csv,
                                          const QString& id,
                                          const QString& end) {
  std::pair<int, int> count;
  for (const QString& row :
       QString::fromStdString(csv).split(QStringLiteral("\r\n"))) {
    if (row.startsWith(id + QLatin1Char(','))) {
      ++count.first;
      count.second += row.endsWith(end) ? 1 : 0;
    }
  }
  return count;
}

}  // namespace

// ---- The snapshot ----

TEST_CASE("a snapshot of the comparison has each member in its slot",
          "[app][export][compare]") {
  Rig rig;
  const MemberId a = rig.landed(pensacola());
  const MemberId b = rig.landed(buoy(1));
  const MemberId c = rig.landed(river());
  rig.set.remove(b);
  rig.set.set_shown(c, false);
  rig.feed.set_measure(SeriesMeasure::residual);
  rig.feed.chart()->zoomAt(0.5, 0.5);

  const view::CompareSnapshot taken = rig.snapshot();
  CHECK(taken.measure == view::Measure{SeriesMeasure::residual});
  CHECK(taken.window == must(rig.feed.chart()->viewport()).window());
  CHECK_FALSE(taken.members[1].has_value());
  const auto gauge = std::get<view::ReadyMember>(must(taken.members[0]).state);
  CHECK(gauge.station.ref() == pensacola());
  CHECK(gauge.station.named().name.view() == "Pensacola");
  // Shared with what the chart shows, not copied.
  CHECK(gauge.display == rig.ready(a).shown->shared());
  CHECK(must(taken.members[0]).shown);
  CHECK_FALSE(must(taken.members[2]).shown);
}

TEST_CASE("a snapshot says why a member has no data",
          "[app][export][compare]") {
  Rig rig{[](const HttpRequest& r) {
    const QString url = r.url.toString();
    if (url.contains(QStringLiteral("42002"))) {
      return json("Not Found", 404);
    }
    if (url.contains(QStringLiteral("8729108"))) {
      return json("nothing here", 404);
    }
    if (url.contains(QStringLiteral("42004"))) {
      return mov::test::providers::hang(r);
    }
    return any_buoy(r);
  }};
  SECTION("on its way") {
    rig.add(buoy(4));
    CHECK(rig.why(0) == Why{NotReady::loading});  // before its turn
    rig.turn();
    CHECK(rig.why(0) == Why{NotReady::loading});
  }
  SECTION("cancelled") {
    const MemberId id = rig.add(buoy(4));
    rig.turn();
    rig.compare->cancel(id);
    CHECK(rig.why(0) == Why{NotReady::cancelled});
  }
  SECTION("the station has none in the range") {
    // It answered: no download failed.
    rig.landed(buoy(2));
    CHECK(rig.why(0) == Why{view::NoSamples{}});
  }
  SECTION("its download failed") {
    rig.landed(ref<Coops>("8729108"));
    CHECK(rig.why(0) == Why{NotReady::failed});
  }
}

// ---- The files ----

TEST_CASE("a comparison's CSV has every member with its own datum",
          "[app][export][compare]") {
  Rig rig;
  rig.landed(pensacola());
  rig.landed(river());
  rig.landed(buoy(1));
  CHECK(rig.refusal(Format::Csv) == QString{});
  CHECK(rig.left_out(Format::Csv).isEmpty());
  const std::string csv = rig.written(Format::Csv);
  const QString msl = QStringLiteral(",MSL");
  const auto [gauge, gauge_msl] = rows_of(csv, QStringLiteral("8729840"), msl);
  CHECK(gauge > 0);
  CHECK(gauge_msl == gauge);
  // Observed only: the measure's, not all of the gauge's.
  CHECK_FALSE(csv.contains("water_level_prediction"));
  const auto [site, site_msl] =
      rows_of(csv, QStringLiteral("USGS-01646500"), msl);
  CHECK(site == 3);
  CHECK(site_msl == 0);
  // The buoy's waves have none.
  const auto [waves, waves_bare] =
      rows_of(csv, QStringLiteral("42001"), QStringLiteral(","));
  CHECK(waves > 0);
  CHECK(waves_bare == waves);

  // One netCDF or IMEDS file holds no two datums, and says whose they are.
  for (const Format format : {Format::StationNetcdf, Format::Imeds}) {
    const QString why = rig.refusal(format);
    CHECK(why.contains(QStringLiteral("USGS-01646500")));
    CHECK(rig.exporter
              .propose(Scope::Compare, format, Series::Shown, Range::Whole)
              .isEmpty());
  }
}

TEST_CASE("the export says which members a file leaves out",
          "[app][export][compare]") {
  Rig rig{[](const HttpRequest& r) {
    return r.url.toString().contains(QStringLiteral("42002"))
               ? json("Not Found", 404)
               : any_buoy(r);
  }};
  rig.landed(buoy(2));
  // Nothing at all: refused, and the reason is that one's.
  CHECK_FALSE(rig.refusal(Format::Csv).isEmpty());
  REQUIRE(rig.left_out(Format::Csv).size() == 1);

  rig.landed(pensacola());
  CHECK(rig.refusal(Format::Csv) == QString{});
  for (const Format format : {Format::Csv, Format::Png}) {
    const QStringList lines = rig.left_out(format);
    REQUIRE(lines.size() == 1);
    CHECK(lines.front().startsWith(QStringLiteral("A 42002")));
  }
  // The toast at the end says the same.
  const QString line = rig.left_out(Format::Csv).front();
  CHECK_FALSE(rig.written(Format::Csv).contains("42002"));
  CHECK(rig.toasts.data(rig.toasts.index(0), NotificationListModel::DetailsRole)
            .toString()
            .contains(line));
  // Hidden, it was not asked for.
  rig.set.set_shown(must(rig.set.members()[0]).id, false);
  CHECK(rig.left_out(Format::Csv).isEmpty());
}

TEST_CASE("predictions that stand in for observations are not left unsaid",
          "[app][export][compare]") {
  // Pensacola's observations did not come, its predictions did (PartialPair).
  Rig rig{[](const HttpRequest& r) {
    return is_coops(r) and not r.url.toString().contains(
                               QStringLiteral("product=predictions"))
               ? json(bytes_of("io/coops/error_no_data.json"))
               : any_buoy(r);
  }};
  rig.landed(pensacola());
  const auto stand_ins = [&rig](Format format) {
    return rig.exporter.standIns(Scope::Compare, format, Series::Shown,
                                 Range::Whole);
  };
  const auto proposed = [&rig](Format format) {
    const QUrl file = rig.exporter.propose(Scope::Compare, format,
                                           Series::Shown, Range::Whole);
    rig.saver.dropProposal();
    return file.fileName();
  };
  const QString named = QStringLiteral("Predicted, not observed: A Pensacola");

  // An IMEDS file could not say it of one station among others.
  CHECK(rig.refusal(Format::Imeds).contains(QStringLiteral("predictions")));
  CHECK(proposed(Format::Imeds).isEmpty());
  REQUIRE(rig.left_out(Format::Imeds).size() == 1);
  CHECK(rig.left_out(Format::Imeds)
            .front()
            .contains(QStringLiteral("only predictions")));
  CHECK(stand_ins(Format::Imeds).isEmpty());

  // The others keep them and say so: the dialog, the file's name, the toast.
  for (const Format format :
       {Format::Csv, Format::StationNetcdf, Format::Png, Format::Pdf}) {
    CHECK(rig.left_out(format).isEmpty());
    CHECK(stand_ins(format) == named);
    CHECK(proposed(format).startsWith(
        QStringLiteral("compare-1-station-predicted-")));
  }
  CHECK(rig.written(Format::Csv).contains("water_level_prediction"));
  const auto toast = [&rig](int role) {
    return rig.toasts.data(rig.toasts.index(0), role).toString();
  };
  CHECK(toast(NotificationListModel::DetailsRole).contains(named));
  CHECK(toast(NotificationListModel::BodyRole)
            .contains(QStringLiteral("predictions")));

  // Asked for themselves they go into any file, which names them.
  rig.feed.set_measure(SeriesMeasure::predicted);
  CHECK(rig.refusal(Format::Imeds) == QString{});
  CHECK(stand_ins(Format::Csv).isEmpty());
  CHECK(rig.written(Format::Imeds)
            .contains("MetOceanViewer_water_level_prediction    UTC"));
}

TEST_CASE("while the units change nothing is exported",
          "[app][export][compare]") {
  mov::test::GlobalPool pool{1};
  Rig rig;
  rig.landed(pensacola());
  rig.landed(river());
  REQUIRE(rig.refusal(Format::Csv) == QString{});
  // Of the file proposed before, nothing changes.
  pool.hold(1);
  REQUIRE(mov::test::drive_until([&] { return pool.holding() == 1; }, 10s));
  rig.display.chooseUnits(1);
  for (const Format format : {Format::Csv, Format::Imeds, Format::StationNetcdf,
                              Format::Png, Format::Pdf}) {
    CHECK(rig.refusal(format).contains(QStringLiteral("units are changing")));
    CHECK(rig.exporter
              .propose(Scope::Compare, format, Series::Shown, Range::Whole)
              .isEmpty());
  }
  pool.release();
  REQUIRE(mov::test::drive_until(
      [&] { return rig.refusal(Format::Csv).isEmpty(); }, 30s));
  const std::string csv = rig.written(Format::Csv);
  CHECK(csv.contains(",ft,"));
  CHECK_FALSE(csv.contains(",m,"));
}

TEST_CASE("a file's data outside the comparison's range are not exported",
          "[app][export][compare]") {
  Rig rig;
  rig.landed(project_station(rig));  // of July 2015
  // Alone it shows all it has, and gives it.
  CHECK(rig.left_out(Format::Csv).isEmpty());
  CHECK(rig.written(Format::Csv).contains("2015-07"));

  rig.landed(pensacola());
  for (const Format format : {Format::Csv, Format::Png}) {
    const QStringList lines = rig.left_out(format);
    REQUIRE(lines.size() == 1);
    CHECK(lines.front().startsWith(QStringLiteral("A ")));
    CHECK(lines.front().contains(QStringLiteral("no data in the range")));
  }
  CHECK_FALSE(rig.written(Format::Csv).contains("2015-07"));
}

TEST_CASE("a comparison's files read back as its series",
          "[app][export][compare]") {
  Rig rig;
  // With its position: a netCDF file has each station's.
  rig.layers.install<Ndbc>(
      mov::test::app::layer_of<Ndbc>(mov::test::app::two_ndbc_stations()));
  rig.landed(pensacola());  // a water level in m
  // An air pressure, as Details shows it of the buoy.
  rig.select(ref<Ndbc>("41002"));
  REQUIRE(rig.settle());
  rig.query.chooseProduct(static_cast<int>(view::NdbcColumn::air_pressure));
  rig.landed(ref<Ndbc>("41002"));
  const view::CompareSnapshot taken = rig.snapshot();
  const auto member = [&taken](std::size_t i) {
    return std::get<view::ReadyMember>(must(taken.members.at(i)).state);
  };
  // The member's line, as the plan takes it.
  const auto line = [&](std::size_t i) {
    const auto shown = view::member_series(
        std::get<SeriesMeasure>(taken.measure), member(i).display);
    REQUIRE(shown.has_value());
    return (*shown)->series();
  };
  const Range range = GENERATE(Range::Whole, Range::Window);
  CAPTURE(range);
  // About a sample of the buoy's.
  const auto whole = must(rig.feed.chart()->viewport()).window();
  const core::TimeSeries pressure = line(1);
  const core::Time middle = pressure.times()[pressure.size() / 2];
  rig.feed.chart()->zoomAt(
      std::chrono::duration<double>{middle - whole.begin()} /
          (whole.end() - whole.begin()),
      0.05);
  const auto window = must(rig.feed.chart()->viewport()).window();
  const auto expected = [&](std::size_t i) {
    return range == Range::Window ? core::slice(line(i), window) : line(i);
  };
  const core::TimeSeries level = line(0);
  REQUIRE(level.meta().unit() != pressure.meta().unit());
  // The buoy has samples in the window and past it.
  REQUIRE(core::slice(pressure, window).size() < pressure.size());
  REQUIRE_FALSE(core::slice(pressure, window).empty());

  SECTION("CSV") {
    const std::string csv = rig.written(Format::Csv, Series::Shown, range);
    // A CSV says no position.
    const core::Location anywhere =
        core::Location::make({.lat = 0.0, .lon = 0.0}).value();
    std::string rows;
    for (const std::size_t i : {std::size_t{0}, std::size_t{1}}) {
      const core::TimeSeries series = expected(i);
      if (series.empty()) {
        continue;
      }
      const view::ReadyMember ready = member(i);
      const auto table =
          io::assemble({{.station = {.id = ready.station.named().id,
                                     .name = ready.station.named().name,
                                     .location = anywhere,
                                     .native = std::nullopt,
                                     .source = std::nullopt},
                         .columns = {series}}});
      REQUIRE(table.has_value());
      const std::string text = io::format_csv(table->table);
      // Its rows, without the header.
      rows += text.substr(text.find('\n') + 1);
    }
    CHECK(csv.substr(csv.find('\n') + 1) == rows);
    CHECK(csv.contains(",hPa,"));
  }
  SECTION("station netCDF") {
    const std::string bytes =
        rig.written(Format::StationNetcdf, Series::Shown, range);
    REQUIRE_FALSE(bytes.empty());
    const auto read =
        io::read_station_netcdf(rig.dir / "target", io::AllStations{}, {});
    REQUIRE(read.has_value());
    const core::StationTable& table = read->value.table;
    // The gauge has nothing in the window.
    std::vector<core::TimeSeries> of_stations{expected(0), expected(1)};
    std::erase_if(of_stations, std::mem_fn(&core::TimeSeries::empty));
    REQUIRE(table.size() == of_stations.size());
    REQUIRE(table.size() == (range == Range::Whole ? 2 : 1));
    for (std::size_t i = 0; i < table.size(); ++i) {
      CAPTURE(i);
      const core::TimeSeries& series = of_stations[i];
      const core::StationIndex at{i};
      const auto column = must(table.column_of(series.meta().quantity()));
      const core::SeriesMeta& meta = table.schema()[column.value()];
      CHECK(meta.unit() == series.meta().unit());
      CHECK(meta.datum() == series.meta().datum());
      CHECK(std::ranges::equal(table.times(at), series.times()));
      CHECK(std::ranges::equal(table.column(at, column), series.samples()));
    }
  }
}

TEST_CASE("a comparison's file is of the press of Export",
          "[app][export][compare]") {
  Rig rig;
  const MemberId a = rig.landed(pensacola());
  const MemberId b = rig.landed(river());
  rig.landed(buoy(1));
  const std::string at_press = rig.written(Format::Csv);
  const std::string image = rig.written(Format::Png);
  const Format format = GENERATE(Format::Csv, Format::Png);
  REQUIRE(not rig.exporter
                  .propose(Scope::Compare, format, Series::Shown, Range::Whole)
                  .isEmpty());
  rig.set.remove(a);
  rig.set.set_shown(b, false);
  rig.feed.set_measure(SeriesMeasure::residual);
  rig.saver.saveTo(url_of(rig.dir / "later"));
  REQUIRE(mov::test::drive_until([&] { return not rig.saver.busy(); }, 60s));
  CHECK(read_bytes(rig.dir / "later") ==
        (format == Format::Csv ? at_press : image));
}

TEST_CASE("a file leaves out exactly the members without a line",
          "[app][export][compare]") {
  Rig rig{[](const HttpRequest& r) {
    return r.url.toString().contains(QStringLiteral("42002"))
               ? json("Not Found", 404)
               : any_buoy(r);
  }};
  const std::vector members{rig.landed(pensacola()),
                            rig.landed(ref<Coops>("8729108")),
                            rig.landed(buoy(1)), rig.landed(buoy(2)),
                            rig.landed(project_station(rig))};
  for (const SeriesMeasure measure :
       {SeriesMeasure::observed, SeriesMeasure::predicted,
        SeriesMeasure::residual}) {
    CAPTURE(measure);
    rig.feed.set_measure(measure);
    const auto planned = view::plan_export(
        view::ImageExport{view::ImageFormat::png}, rig.snapshot());
    REQUIRE(planned.has_value());
    std::vector<std::size_t> left_out;
    std::ranges::transform(
        planned->notes().skipped, std::back_inserter(left_out),
        [](const view::SkippedMember& m) { return m.slot.index(); });
    std::vector<std::size_t> without;
    std::ranges::copy_if(std::views::iota(std::size_t{0}, members.size()),
                         std::back_inserter(without), [&](std::size_t i) {
                           return not rig.shows<app::Drawn>(members[i],
                                                            measure);
                         });
    CHECK(left_out == without);
  }
}

TEST_CASE("the export tells when what it says of a scope may change",
          "[app][export][compare]") {
  Rig rig;
  std::vector<Scope> told;
  QObject::connect(&rig.exporter, &Export::sourceChanged, &rig.context,
                   [&told](Scope scope) { told.push_back(scope); });
  const auto about = [&told](Scope scope, auto change) {
    told.clear();
    change();
    return std::ranges::contains(told, scope);
  };
  // It joins; then it fails, which changes nothing on the comparison's chart.
  CHECK(about(Scope::Compare, [&] { rig.add(ref<Ndbc>("42099")); }));
  CHECK(about(Scope::Compare, [&] {
    rig.turn();
    REQUIRE(rig.land());
  }));
  CHECK(about(Scope::Compare, [&] { rig.landed(pensacola()); }));
  const MemberId a = must(rig.set.members()[1]).id;
  CHECK(about(Scope::Compare, [&] { rig.set.set_shown(a, false); }));
  CHECK(about(Scope::Compare, [&] { rig.set.set_shown(a, true); }));
  CHECK(about(Scope::Compare,
              [&] { rig.feed.set_measure(SeriesMeasure::predicted); }));
  CHECK(about(Scope::Compare, [&] { rig.feed.chart()->zoomAt(0.5, 0.5); }));
  CHECK(about(Scope::Compare, [&] { rig.display.chooseUnits(1); }));
  CHECK(about(Scope::Compare, [&] { rig.set.remove(a); }));

  CHECK(about(Scope::Station, [&] { rig.select(pensacola()); }));
  CHECK(about(Scope::Station, [&] { REQUIRE(rig.settle()); }));
  CHECK_FALSE(std::ranges::contains(told, Scope::Compare));
  CHECK(about(Scope::Station, [&] { rig.details.chart()->zoomAt(0.5, 0.5); }));
  CHECK(about(Scope::Station,
              [&] { rig.details.chart()->setVisible(1, false); }));
  CHECK(about(Scope::Station, [&] { rig.selection.clear(); }));
}

TEST_CASE("a station without a chart is refused in its own words",
          "[app][export]") {
  Rig rig{[](const HttpRequest& r) {
    return is_coops(r) ? json("nothing here", 404) : any_buoy(r);
  }};
  const auto why = [&rig] {
    return rig.exporter.refusal(Scope::Station, Format::Csv, Series::Shown,
                                Range::Whole);
  };
  CHECK(why() == QStringLiteral("No station is selected."));
  rig.select(pensacola());
  CHECK(why() == QStringLiteral("The station's data are still loading."));
  REQUIRE(rig.settle());
  CHECK(why() == QStringLiteral("The station has no data to export: its "
                                "download failed."));
  // At once, though Details needs a turn.
  rig.selection.clear();
  REQUIRE(rig.details.kind() == app::Details::Kind::Loading);
  CHECK(why() == QStringLiteral("No station is selected."));
  // And of a comparison that loads.
  rig.add(river());
  CHECK(rig.refusal(Format::Csv) ==
        QStringLiteral("The stations' data are still loading."));
}

TEST_CASE("each scope asks its own chart", "[app][export][compare]") {
  Rig rig;
  const auto refused = [&rig](Scope scope) {
    return not rig.exporter
                   .refusal(scope, Format::Csv, Series::Shown, Range::Whole)
                   .isEmpty();
  };
  CHECK(refused(Scope::Station));
  CHECK(refused(Scope::Compare));
  rig.landed(river());
  CHECK(refused(Scope::Station));
  CHECK_FALSE(refused(Scope::Compare));
  rig.select(pensacola());
  REQUIRE(rig.settle());
  CHECK_FALSE(refused(Scope::Station));
  CHECK(rig.exporter
            .leftOut(Scope::Station, Format::Csv, Series::Shown, Range::Whole)
            .isEmpty());
}

// ---- The image ----

TEST_CASE("an image of the comparison says what it is of",
          "[app][export][compare][image]") {
  Rig rig;
  rig.landed(pensacola());
  CHECK(rig.words().title == QStringLiteral("Comparison of 1 station"));
  rig.landed(river());
  const app::PictureWords words = rig.words();
  CHECK(words.title == QStringLiteral("Comparison of 2 stations"));
  // The panes of a stacked image are titled by their stations.
  CHECK(words.line == QStringLiteral("Water level · Observed"));
  // The legend's names: whose each line is, beside its letter. The site's name
  // is its id here, which is not said twice.
  CHECK(words.legend_notes ==
        QStringList{QStringLiteral("NOAA CO-OPS · 8729840"),
                    QStringLiteral("USGS")});
  rig.feed.set_measure(SeriesMeasure::residual);
  CHECK(rig.words().line ==
        QStringLiteral("Water level · Observed minus predicted"));

  const Format format = GENERATE(Format::Png, Format::Pdf);
  rig.feed.set_measure(SeriesMeasure::observed);
  CHECK(rig.written(format) ==
        "an image of Comparison of 2 stations with 2 series");
}

TEST_CASE("an image names the stations that it does not show",
          "[app][export][compare][image]") {
  Rig rig{[](const HttpRequest& r) {
    return r.url.toString().contains(QStringLiteral("8729108"))
               ? json("nothing here", 404)
               : any_buoy(r);
  }};
  rig.landed(pensacola());
  rig.landed(ref<Coops>("8729108"));
  rig.landed(river());
  const Format format = GENERATE(Format::Png, Format::Pdf);
  static_cast<void>(rig.written(format));
  CHECK(rig.page.texts().contains(
      QStringLiteral("Not shown: B Panama City (its download failed)")));
  CHECK(rig.left_out(format) ==
        QStringList{QStringLiteral("B Panama City: its download failed")});

  // The site's three values are half an hour of the latest day, the gauge's
  // are at its start.
  const auto of_window = [&rig](const QString& name) {
    const auto text = std::ranges::find_if(
        rig.page.texts(),
        [&name](const QString& t) { return t.contains(name); });
    REQUIRE(text != rig.page.texts().end());
    return text->endsWith(QStringLiteral("no data in this window"));
  };
  CHECK_FALSE(of_window(QStringLiteral("A  Pensacola")));
  rig.feed.chart()->zoomAt(1.0, 0.05);
  rig.feed.chart()->panToEnd();
  static_cast<void>(rig.written(format));
  CHECK(of_window(QStringLiteral("A  Pensacola")));
  CHECK(rig.left_out(format).contains(
      QStringLiteral("A Pensacola: no data in the visible window")));
}

TEST_CASE("an image of the comparison is laid out as the expanded chart",
          "[app][export][compare][image]") {
  Rig rig;
  // Both on their own zero, so in two panes either way; the third shares one.
  rig.landed(buoy(1));
  rig.landed(buoy(2));
  const app::Chart& chart = *rig.feed.chart();
  CHECK(app::picture_panes(chart) == 1);
  int told = 0;
  QObject::connect(&chart, &app::Chart::imageLayoutChanged, &chart,
                   [&told] { ++told; });
  chart.expanded()->setStacked(true);
  // The panel shows it overlaid while the expanded chart is closed.
  CHECK(app::picture_panes(chart) == 1);
  CHECK_FALSE(chart.imageStacked());
  chart.expanded()->setActive(true);
  CHECK(app::picture_panes(chart) == 2);
  CHECK(chart.imageStacked());
  CHECK(told == 2);
  static_cast<void>(rig.exporter.propose(Scope::Compare, Format::Png,
                                         Series::Shown, Range::Whole));
  CHECK(rig.page.asked_panes == 2);
}
