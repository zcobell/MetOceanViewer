// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// app::Chart (mov/app/chart.hpp; docs/chart-design.md §6.1): the one owner of
// the content, the visibility and the window.

#include <QAbstractItemModel>
#include <QList>
#include <QObject>
#include <QString>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <chrono>
#include <limits>
#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include "chart_test_support.hpp"
#include "mov/app/chart.hpp"
#include "mov/app/chart_content.hpp"
#include "mov/app/chart_surface.hpp"
#include "mov/app/series_list_model.hpp"
#include "mov/test/manual_time.hpp"
#include "mov/test/must.hpp"
#include "mov/view/viewport.hpp"

namespace app = mov::app;
namespace core = mov::core;
namespace view = mov::view;
using mov::test::ManualTime;
using mov::test::must;
using namespace mov::test::chart;
using Flags = std::vector<bool>;

namespace {

/// Three days and a millisecond (720 samples 6 minutes apart), ended.
const core::Time after_the_data = t0 + 96h;

core::TimeRange window_of(const app::Chart& chart) {
  return must(chart.viewport()).window();
}

}  // namespace

TEST_CASE("a chart starts empty and can be cleared", "[app][chart]") {
  ManualTime time{after_the_data};
  app::Chart chart{time, time};
  CHECK_FALSE(chart.viewport());
  CHECK_FALSE(chart.state());
  CHECK(chart.visibility().empty());
  CHECK(chart.description().isEmpty());
  // Nothing to act on, and nothing happens.
  const SignalCount moved{chart, &app::Chart::viewportChanged};
  chart.zoomAt(0.5, 0.5);
  chart.panBy(1.0);
  chart.panToEnd();
  chart.resetZoom();
  chart.bring_into_window(t0);
  chart.setVisible(gauge::observed, false);
  CHECK(moved.count == 0);

  chart.set_content(content_from(gauge_specs()), app::Reset{});
  CHECK(chart.viewport().has_value());
  chart.set_content(app::ChartContent{}, app::Reset{});
  CHECK_FALSE(chart.viewport());
  CHECK(chart.visibility().empty());
  CHECK(chart.description().isEmpty());
}

TEST_CASE("Reset shows the whole span and each series at its first",
          "[app][chart]") {
  ManualTime time{after_the_data};
  app::Chart chart{time, time};
  chart.set_content(content_from(gauge_specs()), app::Reset{});
  CHECK(window_of(chart) == chart.content().span());
  CHECK(chart.visibility() == Flags{true, true, false});

  chart.zoomAt(0.5, 0.5);
  chart.setVisible(gauge::observed, false);
  chart.set_content(content_from(gauge_specs()), app::Reset{});
  CHECK(window_of(chart) == chart.content().span());
  CHECK(chart.visibility() == Flags{true, true, false});
}

TEST_CASE("a debut is unseen until a view has shown it",
          "[app][chart][debut]") {
  ManualTime time{after_the_data};
  app::Chart chart{time, time};
  const SignalCount told{chart, &app::Chart::debutsChanged};
  const app::Debut first = chart.new_debut();
  const app::ChartContent content =
      content_from(gauge_specs()).with_debut(first);
  chart.set_content(content, app::Reset{});
  // One for the three series of a fetch.
  CHECK(chart.unseenDebuts() == QList<int>{first.serial});
  CHECK(told.count == 1);
  // The same data again, not shown yet: nothing new to tell.
  chart.set_content(content, app::Reset{});
  CHECK(told.count == 1);
  chart.seeDebuts();
  CHECK(chart.unseenDebuts().isEmpty());
  CHECK(told.count == 2);
  chart.set_content(content, app::Reset{});
  CHECK(chart.unseenDebuts().isEmpty());

  const app::Debut second = chart.new_debut();
  CHECK(second.serial > first.serial);
  chart.set_content(content.with_debut(second), app::Reset{});
  CHECK(chart.unseenDebuts() == QList<int>{second.serial});
  // It left before it was shown.
  chart.set_content(app::ChartContent{}, app::Reset{});
  CHECK(chart.unseenDebuts().isEmpty());
}

TEST_CASE("the same series again keep the window and their visibility",
          "[app][chart]") {
  ManualTime time{after_the_data};
  app::Chart chart{time, time};
  chart.set_content(content_from(gauge_specs()), app::Reset{});
  chart.setVisible(gauge::residual, true);
  chart.setVisible(gauge::predicted, false);
  chart.zoomAt(0.5, 0.25);
  const auto window = window_of(chart);

  SECTION("in another zone and in feet") {
    std::vector<app::ChartSeries> in_feet;
    for (SeriesSpec spec : gauge_specs()) {
      spec.unit = core::LengthUnit::foot;
      in_feet.push_back(chart_series(spec, station("8729840")));
    }
    show_next(chart,
              content_of(std::move(in_feet), std::nullopt, QTimeZone::utc()));
    CHECK(window_of(chart) == window);
    CHECK(chart.visibility() == Flags{true, false, true});
  }
  SECTION("a series that goes takes only its own visibility") {
    auto specs = gauge_specs();
    specs.erase(specs.begin());  // the residual is now series 1
    show_next(chart, content_from(specs));
    CHECK(chart.visibility() == Flags{false, true});
  }
  SECTION("another station's series are not the same series") {
    show_next(chart, content_from(gauge_specs(), std::nullopt, "8735180"));
    CHECK(chart.visibility() == Flags{true, true, false});
    CHECK(window_of(chart) == window);
  }
  SECTION("a grown span keeps the zoomed window") {
    show_next(chart, content_from(gauge_specs(), range(t0 - 240h, t0 + 240h)));
    CHECK(window_of(chart) == window);
  }
  SECTION("a span elsewhere takes the window along") {
    auto specs = gauge_specs();
    for (auto& spec : specs) {
      spec.begin += 2400h;
    }
    show_next(chart, content_from(specs));
    CHECK(window_of(chart).begin() == t0 + 2400h);
    CHECK(window_of(chart).end() - window_of(chart).begin() ==
          window.end() - window.begin());
  }
}

TEST_CASE("a window at the full span follows it", "[app][chart]") {
  ManualTime time{after_the_data};
  app::Chart chart{time, time};
  chart.set_content(content_from(gauge_specs()), app::Reset{});
  show_next(chart, content_from(gauge_specs(), range(t0 - 1h, t0 + 1h)));
  CHECK(window_of(chart) == chart.content().span());
}

TEST_CASE("Restore shows content as it was left", "[app][chart]") {
  ManualTime time{after_the_data};
  app::Chart chart{time, time};
  const auto content = content_from(gauge_specs());
  chart.set_content(content, app::Reset{});
  chart.zoomAt(0.25, 0.25);
  chart.setVisible(gauge::residual, true);
  const app::ChartState left = must(chart.state());

  // Loading: the content goes, and with it all the chart holds.
  chart.set_content(app::ChartContent{}, app::Reset{});
  chart.set_content(content, app::Restore{left});
  CHECK(chart.state() == left);

  // Over another span the window is held to it.
  chart.set_content(content_from(gauge_specs(), std::nullopt, "8735180"),
                    app::Restore{left});
  CHECK(window_of(chart) == left.viewport.window());
  auto later = gauge_specs();
  for (auto& spec : later) {
    spec.begin += 2400h;
  }
  chart.set_content(content_from(later), app::Restore{left});
  CHECK(window_of(chart).begin() == t0 + 2400h);
  CHECK(window_of(chart).end() <= must(chart.content().span()).end());

  // Flags of another content say nothing about this one.
  chart.set_content(content_from({gauge_specs()[gauge::residual]}),
                    app::Restore{left});
  CHECK(chart.visibility() == Flags{false});
}

TEST_CASE("visibility has one owner", "[app][chart]") {
  ManualTime time{after_the_data};
  app::Chart chart{time, time};
  chart.set_content(content_from(gauge_specs()), app::Reset{});
  const SignalCount changed{chart, &app::Chart::visibilityChanged};
  chart.setVisible(gauge::residual, true);
  CHECK(chart.visibility() == Flags{true, true, true});
  chart.setVisible(gauge::residual, true);  // no change, no signal
  chart.setVisible(-1, true);
  chart.setVisible(3, true);
  CHECK(changed.count == 1);
}

TEST_CASE("zoom, pan and reset stay inside the span", "[app][chart]") {
  ManualTime time{after_the_data};
  app::Chart chart{time, time};
  chart.set_content(content_from(gauge_specs()), app::Reset{});
  const auto span = window_of(chart);
  const SignalCount moved{chart, &app::Chart::viewportChanged};

  chart.zoomAt(0.0, 0.5);
  CHECK(moved.count == 1);
  CHECK(window_of(chart).begin() == span.begin());
  chart.panBy(-1.0);  // already at the start: no change, no signal
  CHECK(moved.count == 1);
  chart.panBy(0.5);
  CHECK(moved.count == 2);
  CHECK(window_of(chart).begin() > span.begin());
  chart.panToEnd();
  CHECK(window_of(chart).end() == span.end());
  chart.panToStart();
  CHECK(window_of(chart).begin() == span.begin());
  chart.resetZoom();
  CHECK(window_of(chart) == span);
  CHECK(moved.count == 5);

  // Nothing a wheel or a pinch could send breaks it.
  constexpr double nan = std::numeric_limits<double>::quiet_NaN();
  chart.zoomAt(nan, nan);
  chart.zoomAt(0.5, 0.0);
  chart.panBy(std::numeric_limits<double>::infinity());
  CHECK(window_of(chart) == span);
  chart.zoomAt(nan, 0.5);
  CHECK(window_of(chart).begin() == span.begin());
}

TEST_CASE("the window's place and ends are set by their times",
          "[app][chart]") {
  ManualTime time{after_the_data};
  app::Chart chart{time, time};
  const auto ms = [](core::Time t) { return t.time_since_epoch().count(); };
  chart.panStartTo(0);  // nothing to move
  chart.set_content(content_from(gauge_specs(), range(t0, t0 + 80h)),
                    app::Reset{});
  const SignalCount moved{chart, &app::Chart::viewportChanged};

  chart.setWindowEnd(ms(t0 + 20h));
  CHECK(window_of(chart) == range(t0, t0 + 20h));
  chart.setWindowStart(ms(t0 + 10h));
  CHECK(window_of(chart) == range(t0 + 10h, t0 + 20h));
  chart.panStartTo(ms(t0 + 40h));
  CHECK(window_of(chart) == range(t0 + 40h, t0 + 50h));
  CHECK(moved.count == 3);
  chart.panStartTo(ms(t0 + 40h));  // asked for again: there already
  CHECK(moved.count == 3);

  // Past the ends of the span, however far.
  chart.panStartTo(std::numeric_limits<qint64>::max());
  CHECK(window_of(chart) == range(t0 + 70h, t0 + 80h));
  chart.panStartTo(std::numeric_limits<qint64>::min());
  CHECK(window_of(chart) == range(t0, t0 + 10h));
}

TEST_CASE("bring_into_window pans half a window, or centres", "[app][chart]") {
  ManualTime time{after_the_data};
  app::Chart chart{time, time};
  chart.set_content(content_from(gauge_specs(), range(t0, t0 + 80h)),
                    app::Reset{});
  chart.zoomAt(0.0, 0.1);  // the first 8 hours
  chart.bring_into_window(t0 + 1h);
  CHECK(window_of(chart) == range(t0, t0 + 8h));
  chart.bring_into_window(t0 + 8h);  // the end is not in the window
  CHECK(window_of(chart) == range(t0 + 4h, t0 + 12h));
  chart.bring_into_window(t0 + 3h);
  CHECK(window_of(chart) == range(t0, t0 + 8h));
  chart.bring_into_window(t0 + 50h);
  CHECK(window_of(chart) == range(t0 + 46h, t0 + 54h));
}

TEST_CASE("the description follows the window once it is still",
          "[app][chart]") {
  ManualTime time{after_the_data};
  app::Chart chart{time, time};
  chart.set_content(content_from(gauge_specs()), app::Reset{});
  const QString at_first = chart.description();
  CHECK_FALSE(at_first.isEmpty());

  const SignalCount described{chart, &app::Chart::descriptionChanged};
  for (int frame = 0; frame < 5; ++frame) {
    chart.zoomAt(0.5, 0.9);
    time.advance(400ms);
  }
  CHECK(chart.description() == at_first);
  time.advance(100ms);
  CHECK(chart.description() != at_first);
  CHECK(described.count == 1);

  SECTION("at once when asked: a zoom from the keyboard") {
    const QString settled = chart.description();
    chart.zoomAt(0.5, 0.5);
    chart.describeNow();
    CHECK(chart.description() != settled);
    CHECK(described.count == 2);
    time.advance(1s);  // the wait is over with it
    CHECK(described.count == 2);
  }
  SECTION("at once when a series is hidden") {
    chart.setVisible(gauge::observed, false);
    CHECK(described.count == 2);
    CHECK(chart.description().contains(QStringLiteral("Hidden: Observed")));
  }
}

TEST_CASE("nowChanged comes once a minute until the span ends",
          "[app][chart]") {
  ManualTime time{t0 + 1h};
  app::Chart chart{time, time};
  const SignalCount ticked{chart, &app::Chart::nowChanged};
  time.advance(5min);
  CHECK(ticked.count == 0);  // an empty chart has no now

  chart.set_content(content_from({{.count = 1}}, range(t0, t0 + 2h)),
                    app::Reset{});
  time.advance(10min);
  CHECK(ticked.count == 10);
  // Through the end at t0 + 2 h, once more to take the line away, then no
  // timer is left.
  time.advance(2h);
  CHECK(ticked.count == 55);
  CHECK(time.active_timers() == 0);

  // A range wholly after now waits for it.
  chart.set_content(content_from({{.count = 0}}, range(t0 + 20h, t0 + 30h)),
                    app::Reset{});
  time.advance(1min);
  CHECK(ticked.count == 56);
  chart.set_content(app::ChartContent{}, app::Reset{});
  time.advance(1h);
  CHECK(ticked.count == 56);
}

TEST_CASE("a slot after one that sets other content sees that content",
          "[app][chart]") {
  ManualTime time{after_the_data};
  app::Chart chart{time, time};
  chart.set_content(content_from(gauge_specs()), app::Reset{});
  QObject::connect(&chart, &app::Chart::visibilityChanged, &chart, [&] {
    chart.set_content(content_from({gauge_specs()[0]}), app::Reset{});
  });
  // A list of the series, as Details' chips: it reads every flag there is.
  Flags listed;
  QObject::connect(&chart, &app::Chart::visibilityChanged, &chart,
                   [&] { listed = chart.visibility(); });
  chart.setVisible(gauge::residual, true);
  CHECK(listed == Flags{true});
}

TEST_CASE("a slot sees a whole chart and may change it", "[app][chart]") {
  ManualTime time{after_the_data};
  app::Chart chart{time, time};
  bool whole = true;
  int depth = 0;
  QObject::connect(&chart, &app::Chart::contentChanged, &chart, [&] {
    whole = whole and
            chart.visibility().size() == chart.content().series().size() and
            chart.viewport().has_value() == chart.content().span().has_value();
    if (++depth == 1) {
      // From inside the signal, as Details' install can run.
      chart.set_content(content_from({gauge_specs()[gauge::residual]}),
                        app::Reset{});
      chart.setVisible(gauge::observed, true);
    }
  });
  chart.set_content(content_from(gauge_specs()), app::Reset{});
  CHECK(whole);
  CHECK(depth == 2);
  CHECK(chart.visibility() == Flags{true});
  CHECK(chart.description().startsWith(QStringLiteral("Residual")));
}

TEST_CASE("the signal before new content leaves with nothing changed",
          "[app][chart]") {
  ManualTime time{after_the_data};
  app::Chart chart{time, time};
  chart.set_content(content_from(gauge_specs()), app::Reset{});
  chart.zoomAt(0.5, 0.25);
  const auto before = chart.state();
  const QString described = chart.description();
  int about = 0;
  int changed = 0;
  QObject::connect(&chart, &app::Chart::contentAboutToChange, &chart, [&] {
    ++about;
    CHECK(changed == 0);
    CHECK(chart.content().series().size() == 3);
    CHECK(chart.state() == before);
    CHECK(chart.description() == described);
  });
  QObject::connect(&chart, &app::Chart::contentChanged, &chart, [&] {
    ++changed;
    CHECK(about == 1);
    CHECK(chart.content().series().size() == 1);
  });
  chart.set_content(content_from({gauge_specs()[0]}), app::Reset{});
  CHECK(about == 1);
  CHECK(changed == 1);
}

TEST_CASE("the series' rows are reset by Qt's contract", "[app][chart]") {
  ManualTime time{after_the_data};
  app::Chart chart{time, time};
  const auto three = content_from(gauge_specs());
  const auto one = content_from({gauge_specs()[0]});
  chart.set_content(three, app::Reset{});

  SECTION("the old rows until the reset begins, the new ones after it") {
    const app::SeriesListModel model{chart};
    const ModelMirror mirror{model};  // it checks the old ones
    chart.set_content(one, app::Reset{});
    CHECK(mirror.matches());
    chart.set_content(three, app::Reset{});
    chart.set_content({}, app::Reset{});
    CHECK(mirror.matches());
    CHECK(mirror.resets == 3);
  }
  SECTION("each reset ends once when a slot sets content too") {
    // Heard before the model's own slots, in either signal.
    const bool in_first = GENERATE(true, false);
    CAPTURE(in_first);
    bool once = true;
    const auto nested = [&] {
      if (std::exchange(once, false)) {
        chart.set_content(one, app::Reset{});
      }
    };
    QObject::connect(&chart,
                     in_first ? &app::Chart::contentAboutToChange
                              : &app::Chart::contentChanged,
                     &chart, nested);
    const app::SeriesListModel model{chart};
    int open = 0;
    bool paired = true;
    QObject::connect(&model, &QAbstractItemModel::modelAboutToBeReset, &model,
                     [&] { paired = paired and ++open == 1; });
    QObject::connect(&model, &QAbstractItemModel::modelReset, &model,
                     [&] { paired = paired and --open == 0; });
    const ModelMirror mirror{model};
    chart.set_content(three, app::Reset{});
    CHECK(paired);
    CHECK(open == 0);
    CHECK(mirror.matches());
    CHECK(model.rowCount({}) == (in_first ? 3 : 1));
  }
}

TEST_CASE("all flags are set in one step, and told of once", "[app][chart]") {
  ManualTime time{after_the_data};
  app::Chart chart{time, time};
  chart.set_content(content_from(gauge_specs()), app::Reset{});
  std::vector<Flags> told;
  QObject::connect(&chart, &app::Chart::visibilityChanged, &chart,
                   [&] { told.push_back(chart.visibility()); });
  chart.set_visibility({false, false, true});
  chart.set_visibility({false, false, true});
  CHECK(told == std::vector<Flags>{{false, false, true}});
}
