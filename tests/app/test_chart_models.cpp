// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The chart's list models (mov/app/chart_models.hpp): the signals of a
// change are the fewest that a view can follow, and come after every model
// has its new rows.

#include <QList>
#include <QObject>
#include <QVariant>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators_all.hpp>
#include <cstddef>
#include <random>
#include <utility>
#include <vector>

#include "chart_test_support.hpp"
#include "mov/app/chart_models.hpp"
#include "mov/test/message_capture.hpp"

namespace app = mov::app;
using namespace mov::test::chart;
using Rows = std::vector<app::ChartListModel::Row>;

namespace {

/// Three columns, as TimeTickListModel's.
[[nodiscard]] app::ChartListModel::Row row(std::size_t key, double x,
                                           const char* text = "") {
  return {.key = key, .cells = {x, QString::fromUtf8(text), false}};
}

void show(app::ChartListModel& model, Rows rows) {
  model.stage(std::move(rows));
  model.commit();
  model.announce();
}

}  // namespace

TEST_CASE("a chart list model says the least there is to say",
          "[app][chart][chart_models]") {
  app::TimeTickListModel model;
  show(model, {row(1, 10), row(2, 20), row(3, 30), row(4, 40)});
  const ModelMirror mirror{model};

  SECTION("the same rows: nothing") {
    show(model, {row(1, 10), row(2, 20), row(3, 30), row(4, 40)});
    CHECK(mirror.cells + mirror.inserted + mirror.removed == 0);
  }
  SECTION("one cell") {
    show(model, {row(1, 10), row(2, 21), row(3, 30), row(4, 40)});
    CHECK(mirror.cells == 1);
    CHECK(mirror.inserted + mirror.removed == 0);
  }
  SECTION("rows gone from the middle") {
    show(model, {row(1, 10), row(4, 40)});
    CHECK(mirror.removed == 2);
    CHECK(mirror.cells + mirror.inserted == 0);
  }
  SECTION("rows new at the front") {
    show(model, {row(8, 1), row(9, 2), row(1, 10), row(2, 20), row(3, 30),
                 row(4, 40)});
    CHECK(mirror.inserted == 2);
    CHECK(mirror.cells + mirror.removed == 0);
  }
  SECTION("nothing left") {
    show(model, {});
    CHECK(mirror.removed == 4);
  }
  CHECK(mirror.matches());
  CHECK(mirror.resets == 0);
}

TEST_CASE("a view can follow any change of a chart list model",
          "[app][chart][chart_models]") {
  const auto seed = GENERATE(range(0U, 40U));
  // Fixed seeds: a failure comes back.
  std::mt19937 random{seed};  // NOLINT(bugprone-random-generator-seed)
  const auto below = [&random](unsigned n) {
    return std::size_t{random() % n};
  };
  app::TimeTickListModel model;
  const ModelMirror mirror{model};
  for (int step = 0; step < 25; ++step) {
    Rows next;
    std::size_t key = 0;
    for (std::size_t n = below(6); n > 0; --n) {
      key += 1 + below(2);
      next.push_back(row(key, static_cast<double>(below(3))));
    }
    show(model, next);
    REQUIRE(mirror.matches());
    REQUIRE(model.rowCount({}) == static_cast<int>(next.size()));
  }
  CHECK(mirror.resets == 0);
}

TEST_CASE("models change together", "[app][chart][chart_models]") {
  app::TimeTickListModel first;
  app::TimeTickListModel second;
  show(first, {row(1, 1)});
  show(second, {row(1, 1)});
  const auto rows_of = [&] {
    return std::pair{first.rowCount({}), second.rowCount({})};
  };
  std::vector<std::pair<int, int>> before;
  std::vector<std::pair<int, int>> after;
  for (const auto* model : {&first, &second}) {
    QObject::connect(model, &QAbstractItemModel::rowsAboutToBeInserted, model,
                     [&] { before.push_back(rows_of()); });
    QObject::connect(model, &QAbstractItemModel::rowsInserted, model,
                     [&] { after.push_back(rows_of()); });
  }
  first.stage({row(1, 1), row(2, 2)});
  second.stage({row(1, 1), row(2, 2), row(3, 3)});
  first.commit();
  second.commit();
  first.announce();
  second.announce();
  CHECK(before == std::vector{std::pair{1, 1}, std::pair{1, 1}});
  CHECK(after == std::vector{std::pair{2, 3}, std::pair{2, 3}});
}

TEST_CASE("a chart list model answers only for its rows and roles",
          "[app][chart][chart_models]") {
  app::TimeTickListModel model;
  show(model, {row(1, 10, "14:00")});
  using Tick = app::TimeTickListModel;
  CHECK(model.data(model.index(0), Tick::TextRole) == QStringLiteral("14:00"));
  CHECK_FALSE(model.data(model.index(0), Qt::DisplayRole).isValid());
  CHECK_FALSE(model.data(model.index(0), Tick::NamesDateRole + 1).isValid());
  CHECK_FALSE(model.data(model.index(3), Tick::XRole).isValid());
  CHECK(model.rowCount(model.index(0)) == 0);  // a list, not a tree
}

// A delegate asks once more, with no index, as its row is removed.
TEST_CASE("a chart list model answers no index without a warning",
          "[app][chart][chart_models]") {
  app::TimeTickListModel model;
  show(model, {row(1, 10, "14:00")});
  const mov::test::MessageCapture messages;
  CHECK_FALSE(model.data({}, app::TimeTickListModel::TextRole).isValid());
  CHECK(messages.messages().empty());
}

TEST_CASE("the chart models' role names", "[app][chart][chart_models]") {
  // What QML's delegates require, by name.
  using Names = QHash<int, QByteArray>;
  using Ticks = app::TimeTickListModel;
  CHECK(Ticks{}.roleNames() == Names{{Ticks::XRole, "x"},
                                     {Ticks::TextRole, "label"},
                                     {Ticks::NamesDateRole, "namesDate"}});
  using Values = app::ValueTickListModel;
  CHECK(Values{}.roleNames() == Names{{Values::YRole, "y"},
                                      {Values::TextRole, "label"},
                                      {Values::ZeroLineRole, "zeroLine"}});
  using Panes = app::PaneListModel;
  CHECK(Panes{}.roleNames() == Names{{Panes::TitleRole, "title"},
                                     {Panes::UnitRole, "unit"},
                                     {Panes::LeadsContentRole, "leadsContent"},
                                     {Panes::MinValueRole, "minValue"},
                                     {Panes::MaxValueRole, "maxValue"},
                                     {Panes::ValueTicksRole, "valueTicks"},
                                     {Panes::SeriesRole, "series"},
                                     {Panes::EmptyTextRole, "emptyText"}});
  using Readout = app::ReadoutListModel;
  CHECK(Readout{}.roleNames() == Names{{Readout::LabelRole, "label"},
                                       {Readout::SwatchRole, "swatch"},
                                       {Readout::LetterRole, "letter"},
                                       {Readout::PredictedRole, "predicted"},
                                       {Readout::VisibleRole, "seriesVisible"},
                                       {Readout::DrawnRole, "drawn"},
                                       {Readout::StateRole, "valueState"},
                                       {Readout::TextRole, "valueText"},
                                       {Readout::DotShownRole, "dotShown"},
                                       {Readout::DotPaneRole, "dotPane"},
                                       {Readout::DotXRole, "dotX"},
                                       {Readout::DotYRole, "dotY"}});
}
