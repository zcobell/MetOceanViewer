// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// Exporting a comparison (mov/app/export_source.hpp, mov/app/export.hpp;
// docs/chart-design.md §6.4, §7.4): what a snapshot holds of each member in
// each state, the files, the members that they leave out, and what an image
// says.

#include <QString>
#include <QStringList>
#include <QThreadPool>
#include <QUrl>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <chrono>
#include <cstddef>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include "catalog_test_support.hpp"
#include "compare_fetch_rig.hpp"
#include "export_test_support.hpp"
#include "mov/app/chart.hpp"
#include "mov/app/chart_surface.hpp"
#include "mov/app/compare_chart_feed.hpp"
#include "mov/app/compare_set.hpp"
#include "mov/app/export.hpp"
#include "mov/app/export_source.hpp"
#include "mov/app/image_page.hpp"
#include "mov/app/netcdf_queue.hpp"
#include "mov/app/notification_list_model.hpp"
#include "mov/app/toast.hpp"
#include "mov/test/must.hpp"
#include "mov/test/providers/fake_transport.hpp"
#include "mov/test/providers/provider_test_support.hpp"
#include "mov/test/providers/station_answers.hpp"
#include "mov/test/qt_drive.hpp"
#include "mov/test/scratch_dir.hpp"
#include "mov/test/time_range_strings.hpp"
#include "mov/view/compare.hpp"
#include "mov/view/export.hpp"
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
using mov::test::providers::FakeTransport;
using mov::test::providers::HttpRequest;
using mov::test::providers::json;
using mov::view::Measure;
using mov::view::NotReady;
using Scope = Export::Scope;
using Format = Export::Format;
using Series = Export::Series;
using Range = Export::Range;
namespace app = mov::app;
namespace view = mov::view;
using namespace std::chrono_literals;
using Why = std::variant<NotReady, view::NoSamples>;

const auto buoy = [](int n) { return ref<Ndbc>(std::to_string(42000 + n)); };

/// The compared stations with their chart, and an Export of it.
struct Rig : mov::test::app::CompareFetchRig {
  explicit Rig(FakeTransport::Script script = any_buoy)
      : CompareFetchRig{std::move(script)} {}

  [[nodiscard]] app::StationSources stations() const {
    return {.catalogs = layers, .projects = projects};
  }
  [[nodiscard]] app::ComparisonSources comparison() const {
    return {.set = set, .fetch = *compare, .feed = feed};
  }
  [[nodiscard]] view::CompareSnapshot snapshot() const {
    return compare_snapshot(comparison(), stations());
  }
  /// Why the member in slot `i` has no series.
  [[nodiscard]] Why why(std::size_t i) const {
    const view::CompareSnapshot taken = snapshot();
    const view::CompareMember member = must(taken.members.at(i));
    REQUIRE(std::holds_alternative<view::WaitingMember>(member.state));
    return std::get<view::WaitingMember>(member.state).why;
  }
  [[nodiscard]] QString refusal(Format format) const {
    return exporter.refusal(Scope::Comparison, format, Series::Shown,
                            Range::Fetched);
  }
  [[nodiscard]] QStringList left_out(Format format) const {
    return exporter.leftOut(Scope::Comparison, format, Series::Shown,
                            Range::Fetched);
  }
  /// Exports the comparison, and gives the file back.
  [[nodiscard]] std::string written(Format format,
                                    Series series = Series::Shown) {
    REQUIRE(
        not exporter.propose(Scope::Comparison, format, series, Range::Fetched)
                .isEmpty());
    exporter.saveTo(url_of(dir / "target"));
    REQUIRE(
        mov::test::drive_until([this] { return not exporter.busy(); }, 60s));
    REQUIRE(toasts.data(toasts.index(0), NotificationListModel::KindRole)
                .value<Toast::Kind>() == Toast::Kind::success);
    return read_bytes(dir / "target");
  }
  /// What an image of the comparison says.
  [[nodiscard]] app::PictureWords words() const {
    return comparison_source(comparison(), stations()).words();
  }

  ScratchDir dir;
  NotificationListModel toasts{time};
  app::CompareChartFeed feed{{.set = set,
                              .fetch = *compare,
                              .display = display,
                              .stations = stations()},
                             time,
                             time};
  mov::test::app::FakePage page;
  app::NetcdfQueue queue;
  QThreadPool image_pool;
  Export exporter{app::ExportServices{
      .station = station_source(*details.chart(), stations()),
      .comparison = comparison_source(comparison(), stations()),
      .netcdf = queue,
      .image_page = page.source(),
      .image_pool = image_pool,
      .toasts = toasts,
      .clock = time,
      .timers = time}};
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
  rig.feed.set_measure(Measure::residual);
  rig.feed.chart()->zoomAt(0.5, 0.5);

  const view::CompareSnapshot taken = rig.snapshot();
  CHECK(taken.measure == Measure::residual);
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
  const QString mllw = QStringLiteral(",MLLW");
  const auto [gauge, gauge_mllw] =
      rows_of(csv, QStringLiteral("8729840"), mllw);
  CHECK(gauge > 0);
  CHECK(gauge_mllw == gauge);
  // Observed only: the measure's, not all of the gauge's.
  CHECK_FALSE(csv.contains("water_level_prediction"));
  const auto [site, site_mllw] =
      rows_of(csv, QStringLiteral("USGS-01646500"), mllw);
  CHECK(site == 3);
  CHECK(site_mllw == 0);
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
              .propose(Scope::Comparison, format, Series::Shown, Range::Fetched)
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

TEST_CASE("each scope asks its own chart", "[app][export][compare]") {
  Rig rig;
  const auto refused = [&rig](Scope scope) {
    return not rig.exporter
                   .refusal(scope, Format::Csv, Series::Shown, Range::Fetched)
                   .isEmpty();
  };
  CHECK(refused(Scope::Station));
  CHECK(refused(Scope::Comparison));
  rig.landed(river());
  CHECK(refused(Scope::Station));
  CHECK_FALSE(refused(Scope::Comparison));
  rig.select(pensacola());
  REQUIRE(rig.settle());
  CHECK_FALSE(refused(Scope::Station));
  CHECK(rig.exporter
            .leftOut(Scope::Station, Format::Csv, Series::Shown, Range::Fetched)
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
  rig.feed.set_measure(Measure::residual);
  CHECK(rig.words().line ==
        QStringLiteral("Residual · Observed minus predicted"));

  const Format format = GENERATE(Format::Png, Format::Pdf);
  rig.feed.set_measure(Measure::observed);
  CHECK(rig.written(format) ==
        "an image of Comparison of 2 stations with 2 series");
}

TEST_CASE("an image of the comparison is laid out as the expanded chart",
          "[app][export][compare][image]") {
  Rig rig;
  // Both on their own zero, so in two panes either way; the third shares one.
  rig.landed(buoy(1));
  rig.landed(buoy(2));
  const app::Chart& chart = *rig.feed.chart();
  CHECK(app::picture_panes(chart) == 1);
  chart.expanded()->setStacked(true);
  // The panel shows it overlaid while the expanded chart is closed.
  CHECK(app::picture_panes(chart) == 1);
  chart.expanded()->setActive(true);
  CHECK(app::picture_panes(chart) == 2);
  static_cast<void>(rig.exporter.propose(Scope::Comparison, Format::Png,
                                         Series::Shown, Range::Fetched));
  CHECK(rig.page.asked_panes == 2);
}
