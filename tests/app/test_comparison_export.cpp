// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The statistics of the comparison as a file (mov/app/comparison_export.hpp):
// what the card shows is what is in it. The format is
// tests/io/test_skill_csv.cpp's.

#include <QRegularExpression>
#include <QString>
#include <QStringList>
#include <QThreadPool>
#include <QUrl>
#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <filesystem>
#include <iterator>
#include <optional>
#include <string>
#include <vector>

#include "comparison_rig.hpp"
#include "export_test_support.hpp"
#include "mov/app/chart.hpp"
#include "mov/app/comparison_card.hpp"
#include "mov/app/comparison_export.hpp"
#include "mov/app/comparison_models.hpp"
#include "mov/app/details.hpp"
#include "mov/app/file_saver.hpp"
#include "mov/app/netcdf_queue.hpp"
#include "mov/app/notification_list_model.hpp"
#include "mov/core/datum.hpp"
#include "mov/core/skill.hpp"
#include "mov/test/must.hpp"
#include "mov/test/providers/fake_transport.hpp"
#include "mov/test/qt_drive.hpp"
#include "mov/test/scratch_dir.hpp"
#include "mov/view/comparison.hpp"
#include "mov/view/layer_id.hpp"
#include "project_layer_fixtures.hpp"
#include "run_pair_support.hpp"

namespace {

namespace app = mov::app;
namespace core = mov::core;
using mov::test::must;
using mov::test::ScratchDir;
using mov::test::app::add_level;
using mov::test::app::add_run;
using mov::test::app::CardRig;
using mov::test::app::run_of_five_days;
using mov::test::app::url_of;
using mov::test::providers::answer;
using mov::test::providers::HttpRequest;
using namespace std::chrono_literals;

/// A comparison, and what saves it.
struct Rig : CardRig {
  using CardRig::CardRig;

  /// The cells of the file that is proposed, by line.
  [[nodiscard]] std::vector<QStringList> saved() {
    const QUrl proposed = files.proposeStatistics();
    REQUIRE(not proposed.isEmpty());
    CHECK(proposed.fileName() == QStringLiteral("statistics-Pensacola.csv"));
    const std::filesystem::path file = dir / "statistics.csv";
    saver.saveTo(url_of(file));
    REQUIRE(until([this] { return not saver.busy(); }));
    const QStringList lines =
        QString::fromStdString(mov::test::read_bytes(file))
            .split(QStringLiteral("\r\n"), Qt::SkipEmptyParts);
    std::vector<QStringList> cells;
    // A comma with an even number of quotes after it is between two cells.
    static const QRegularExpression between{
        QStringLiteral(R"re(,(?=(?:[^"]*"[^"]*")*[^"]*$))re")};
    std::ranges::transform(
        lines, std::back_inserter(cells),
        [](const QString& line) { return line.split(between); });
    return cells;
  }

  ScratchDir dir;
  app::NotificationListModel toasts{time};
  app::NetcdfQueue queue;
  QThreadPool image_pool;
  app::FileSaver saver{app::FileSaverServices{.netcdf = queue,
                                              .image_pool = image_pool,
                                              .toasts = toasts,
                                              .clock = time,
                                              .timers = time}};
  app::ComparisonExport files{{.card = card, .saver = saver}};
};

/// The cell of `run` in the column `name`.
[[nodiscard]] QString cell(const std::vector<QStringList>& lines,
                           std::size_t run, const char* name) {
  const qsizetype column = lines.front().indexOf(QString::fromLatin1(name));
  CAPTURE(name);
  REQUIRE(column >= 0);
  REQUIRE(lines.at(run + 1).size() == lines.front().size());
  return lines.at(run + 1).at(column);
}

/// Whether the measures of `run` in the file are those of the card, to the last
/// digit.
[[nodiscard]] bool same_measures(const std::vector<QStringList>& lines,
                                 std::size_t run,
                                 const mov::view::Compared& on_screen) {
  const core::Skill& skill = on_screen.skill;
  return cell(lines, run, "bias").toDouble() == skill.bias and
         cell(lines, run, "rmse").toDouble() == skill.rmse and
         cell(lines, run, "r_squared").toDouble() == must(skill.r_squared) and
         cell(lines, run, "matched_times").toULongLong() ==
             on_screen.matched.values().size();
}

}  // namespace

TEST_CASE("the statistics are saved as the table has them",
          "[app][comparison][export]") {
  Rig rig{mov::test::app::answer_every_hour};
  const mov::view::LayerId late =
      add_run(rig.projects, run_of_five_days(), QStringLiteral("Late"));
  mov::test::app::shift(rig.projects, late, 0.0, 48h);
  rig.select_gauge();
  REQUIRE(rig.has_rows(2));

  const auto same_as_shown = [&rig](const std::vector<QStringList>& lines) {
    const auto shown = must(rig.card.on_screen());
    REQUIRE(lines.size() == 3);
    return same_measures(lines, 0, shown.runs[0].comparison.value()) and
           same_measures(lines, 1, shown.runs[1].comparison.value());
  };
  const std::vector<QStringList> own = rig.saved();
  CHECK(same_as_shown(own));
  CHECK(cell(own, 0, "run") == QStringLiteral("Fine mesh"));
  CHECK(cell(own, 1, "run") == QStringLiteral("Late"));
  CHECK(cell(own, 0, "run_changes").isEmpty());
  CHECK(cell(own, 1, "run_changes").endsWith(QStringLiteral(" later")));
  CHECK(cell(own, 0, "gauge_source") == QStringLiteral("NOAA CO-OPS"));
  CHECK(cell(own, 0, "gauge_id") == QStringLiteral("8729840"));
  CHECK(cell(own, 0, "gauge_name") == QStringLiteral("Pensacola"));
  CHECK(cell(own, 0, "compared_with") == QStringLiteral("observed"));
  CHECK(cell(own, 0, "unit") == QStringLiteral("m"));
  CHECK(cell(own, 0, "datum") == QStringLiteral("NAVD88"));
  CHECK(cell(own, 0, "asked_from_utc") ==
        QStringLiteral("2020-09-14T00:00:00.000Z"));
  CHECK(cell(own, 0, "times_used") == QStringLiteral("its own"));

  SECTION("at the same times") {
    rig.card.setSameTimes(true);
    const std::vector<QStringList> common = rig.saved();
    CHECK(same_as_shown(common));
    CHECK(cell(common, 0, "times_used") ==
          QStringLiteral("common to all runs"));
    CHECK(cell(common, 0, "peak_times_used") == QStringLiteral("its own"));
    CHECK(cell(common, 0, "matched_times") == cell(common, 1, "matched_times"));
    CHECK(cell(common, 0, "matched_times") != cell(own, 0, "matched_times"));
  }
  SECTION("of the window") {
    rig.card.setOfWindow(true);
    rig.details.chart()->zoomAt(0.5, 0.25);
    rig.time.advance(app::ComparisonCard::settle_time);
    REQUIRE(rig.until([&rig] { return rig.card.is_settled(); }));
    const std::vector<QStringList> window = rig.saved();
    CHECK(same_as_shown(window));
    CHECK(cell(window, 0, "asked_from_utc") ==
          QStringLiteral("2020-09-15T21:00:00.000Z"));
    CHECK(cell(window, 0, "asked_to_utc") ==
          QStringLiteral("2020-09-17T03:00:00.000Z"));
    CHECK(cell(window, 0, "matched_times") != cell(own, 0, "matched_times"));
  }
}

TEST_CASE("a run without numbers is in the file with the reason",
          "[app][comparison][export]") {
  Rig rig{mov::test::app::answer_every_hour};
  static_cast<void>(add_level(rig, std::nullopt, QStringLiteral("Unstated")));
  rig.select_gauge();
  REQUIRE(rig.has_rows(2));
  const std::vector<QStringList> lines = rig.saved();
  CHECK(cell(lines, 1, "bias").isEmpty());
  CHECK(cell(lines, 1, "unit").isEmpty());
  CHECK(cell(lines, 1, "remark") == rig.rows()[1].reason);
  CHECK(not rig.rows()[1].reason.isEmpty());
  // The peak of the other is told, or why it is not.
  CHECK(cell(lines, 0, "remark") ==
        (rig.rows()[0].peak_known ? QString{} : rig.rows()[0].peak));
}

TEST_CASE("the datum in the file is the gauge's", "[app][comparison][export]") {
  Rig rig{mov::test::app::answer_every_hour};
  static_cast<void>(
      add_level(rig, core::VerticalDatum::mllw, QStringLiteral("Above MLLW")));
  rig.select_gauge();
  REQUIRE(rig.has_rows(2));
  const std::vector<QStringList> lines = rig.saved();
  CHECK(cell(lines, 0, "datum") == QStringLiteral("NAVD88"));
  CHECK(cell(lines, 1, "datum") == QStringLiteral("NAVD88"));
  CHECK(
      cell(lines, 1, "remark").contains(QStringLiteral("Above MLLW on MLLW")));
}

TEST_CASE("a remark has its days in UTC", "[app][comparison][export]") {
  Rig rig{mov::test::app::answer_every_hour};
  rig.set_zone("America/Chicago");
  const mov::view::LayerId late =
      add_run(rig.projects, run_of_five_days(), QStringLiteral("Late"));
  mov::test::app::shift(rig.projects, late, 0.0, 24h * 30);
  rig.select_gauge();
  REQUIRE(rig.has_rows(2));
  CHECK(rig.rows()[1].reason ==
        QStringLiteral("Late covers Oct 13 – 18, 2020."));
  CHECK(cell(rig.saved(), 1, "remark") ==
        QStringLiteral("\"Late covers Oct 14 – 19, 2020.\""));
}

TEST_CASE("a higher peak far from the observed one is in the file",
          "[app][comparison][export]") {
  Rig rig{mov::test::app::storm_of_five_days};
  rig.projects.remove(0);
  // As the gauge, and highest in the fifth day.
  static_cast<void>(
      add_run(rig.projects, mov::test::app::run_of_level([](double hours) {
                return mov::test::app::storm_level(hours) +
                       (3.0 * std::exp(-std::pow((hours - 100.0) / 3.0, 2)));
              }),
              QStringLiteral("Two storms")));
  rig.select_gauge();
  REQUIRE(rig.has_rows(1));
  const std::vector<QStringList> lines = rig.saved();
  const double highest = cell(lines, 0, "peak_modeled_beyond_reach").toDouble();
  CHECK(highest > 2.5);
  CHECK(highest > cell(lines, 0, "peak_modeled").toDouble());
  CHECK(cell(lines, 0, "peak_modeled_beyond_reach_utc") ==
        QStringLiteral("2020-09-18T04:00:00.000Z"));
  CHECK(cell(lines, 0, "remark") ==
        QStringLiteral("The highest value of the run is more than 6 h from the "
                       "observed peak."));
}

TEST_CASE("without numbers on the screen there is no file",
          "[app][comparison][export]") {
  SECTION("nothing is selected") {
    Rig rig;
    CHECK(rig.files.proposeStatistics().isEmpty());
  }
  SECTION("the gauge is on its way") {
    Rig rig{[](const HttpRequest& r) {
      auto response = answer(r);
      response.when = mov::test::providers::Hang{};
      return response;
    }};
    rig.select(mov::test::app::station_of_run(rig.run));
    REQUIRE(rig.until([&rig] { return rig.card.hasRuns(); }));
    CHECK(rig.files.proposeStatistics().isEmpty());
    CHECK(rig.saver.idle());
  }
}
