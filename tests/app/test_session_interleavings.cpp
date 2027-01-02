// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// What happens while a session is saved or opened (mov/app/sessions.hpp): the
// user goes on working, a file or an answer comes, another open is asked for.
// Whatever it is, no work is lost and none gets into another session.

#include <QList>
#include <QObject>
#include <QString>
#include <QThreadPool>
#include <QUrl>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <chrono>
#include <cstddef>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <thread>
#include <type_traits>
#include <vector>

#include "catalog_test_support.hpp"
#include "mov/app/add_data.hpp"
#include "mov/app/app_state.hpp"
#include "mov/app/compare.hpp"
#include "mov/app/compare_panel.hpp"
#include "mov/app/compare_set.hpp"
#include "mov/app/details.hpp"
#include "mov/app/notification_list_model.hpp"
#include "mov/app/project_layer_list_model.hpp"
#include "mov/app/query.hpp"
#include "mov/app/selection.hpp"
#include "mov/app/session_install.hpp"
#include "mov/app/session_parts.hpp"
#include "mov/app/sessions.hpp"
#include "mov/io/session.hpp"
#include "mov/test/file_text.hpp"
#include "mov/test/fixture.hpp"
#include "mov/test/global_pool.hpp"
#include "mov/test/must.hpp"
#include "mov/test/providers/fake_transport.hpp"
#include "mov/test/providers/station_answers.hpp"
#include "mov/test/qt_drive.hpp"
#include "mov/test/scratch_dir.hpp"
#include "mov/view/add_data.hpp"
#include "project_layer_fixtures.hpp"
#include "session_rig.hpp"

namespace {

namespace app = mov::app;
namespace io = mov::io;
namespace view = mov::view;
using app::Sessions;
using namespace mov::test::app;
using namespace std::chrono_literals;

// The name of one session over half of another would be saved over it. Of the
// function and not of a call: to move its argument may take memory with MSVC's
// library.
static_assert(std::is_same_v<decltype(&app::install_session),
                             void (*)(const app::SessionParts&,
                                      app::PreparedSession) noexcept>);

[[nodiscard]] QUrl fixture_url(const char* relative) {
  return QUrl::fromLocalFile(
      QString::fromStdU16String(mov::test::fixture(relative).u16string()));
}
[[nodiscard]] std::size_t layers_in(const std::filesystem::path& path) {
  const auto read = io::read_session(path, {});
  REQUIRE(read.has_value());
  return read->value.work.layers.size();
}
void add_run(SessionRig& rig, const char* name) {
  add_table(*rig.state->projectLayers(), run_table(), QString::fromUtf8(name));
}

/// A rig with `path` saved, of two layers, and a new session in it.
struct SavedRig : SessionRig {
  SavedRig() {
    fill();
    REQUIRE(save(path));
    REQUIRE(sessions->start_new());
    REQUIRE(settle());
  }
  std::filesystem::path path = files / "ivan.movs";
};

}  // namespace

// ---- Files that are still being added --------------------------------------

TEST_CASE("a file still being added is for the session before",
          "[app][sessions]") {
  SavedRig rig;
  app::AddData& add = *rig.state->addData();
  const auto status = [&add] { return add.files()->files().at(0).status; };
  // After the sections, which point the rig at it.
  Gate gate;
  std::optional<Sessions> held;

  SECTION("one that waits for its options") {
    add.addFiles({fixture_url("io/hwm/hwm_header.csv")});
    REQUIRE(mov::test::drive_until(
        [&] {
          return not add.files()->files().empty() and
                 status() == view::AddStatus::needs_options;
        },
        30s));
    const auto stake = rig.sessions->at_stake();
    REQUIRE(stake.has_value());
    CHECK_FALSE(mov::test::must(stake).changed);
    CHECK(mov::test::must(stake).files.size() == 1);
    rig.open_anyway(rig.path);
    CHECK(rig.told("Opened ivan.movs"));
  }
  SECTION("one that is read while a file is opened") {
    rig.sessions = &held.emplace(rig.services(gate.on_step("tell")));
    int kept_back = 0;
    QObject::connect(&*held, &Sessions::openHeld, &*held,
                     [&kept_back] { ++kept_back; });
    REQUIRE(held->open(rig.path));
    REQUIRE(mov::test::drive_until([&] { return gate.reached() == 1; }, 30s));
    // Taken now, so that the file is read when the session comes.
    add.addFiles({fixture_url("io/hwm/hwm_header.csv")});
    REQUIRE(mov::test::drive_until(
        [&] { return status() == view::AddStatus::needs_options; }, 30s));
    gate.let_go();
    REQUIRE(rig.settle());
    // The user has not agreed to lose it.
    CHECK(kept_back == 1);
    CHECK_FALSE(held->has_file());
    REQUIRE(status() == view::AddStatus::needs_options);
    rig.open_anyway(rig.path);
    CHECK(kept_back == 1);
  }
  SECTION("one that is there when a new session is started") {
    add.addFiles({fixture_url("io/hwm/hwm_header.csv")});
    REQUIRE(mov::test::drive_until(
        [&] {
          return not add.files()->files().empty() and
                 status() == view::AddStatus::needs_options;
        },
        30s));
    REQUIRE(rig.sessions->start_new());
  }
  CHECK(status() == view::AddStatus::cancelled);
  CHECK_FALSE(add.files()->files().at(0).message.isEmpty());
  add.addAll();
  REQUIRE(pool_is_idle());
  REQUIRE(rig.settle());
  CHECK(rig.state->projectLayers()->count() ==
        (rig.sessions->has_file() ? 2 : 0));
  CHECK_FALSE(rig.sessions->changed());
}

// ---- One run at a time ------------------------------------------------------

TEST_CASE("whoever hears that nothing runs can start the next",
          "[app][sessions]") {
  SavedRig rig;
  const auto other = rig.files / "other.movs";
  add_run(rig, "a.nc");
  REQUIRE(rig.save(other));
  REQUIRE(rig.sessions->start_new());
  Gate gate;
  Sessions held{rig.services(gate.on_step("read"))};
  rig.sessions = &held;

  SECTION("another open") {
    int told = 0;
    QObject::connect(&held, &Sessions::busyChanged, &held, [&] {
      if (++told == 1) {
        static_cast<void>(held.open(other));
      }
    });
    REQUIRE(held.open(rig.path));
    gate.let_go();
    REQUIRE(rig.settle());
    REQUIRE(pool_is_idle());
    REQUIRE(rig.settle());
    CHECK(held.file() == app::SessionFileState{app::SavedIn{.path = other}});
    CHECK(rig.state->projectLayers()->count() == 1);
  }
  SECTION("a save, as an open ends by a new session") {
    const auto third = rig.files / "third.movs";
    // Not in the new one.
    add_run(rig, "b.nc");
    REQUIRE(held.open(rig.path, held.at_stake()));
    REQUIRE(held.opening());
    QObject::connect(&held, &Sessions::busyChanged, &held, [&] {
      if (not held.opening() and not held.saving() and
          not std::filesystem::exists(third)) {
        static_cast<void>(held.save_as(third));
      }
    });
    REQUIRE(held.start_new());
    gate.let_go();
    REQUIRE(rig.settle());
    REQUIRE(pool_is_idle());
    // What was saved is what is shown.
    CHECK(held.file() == app::SessionFileState{app::SavedIn{.path = third}});
    CHECK(layers_in(third) == 0);
    CHECK(rig.state->projectLayers()->count() == 0);
  }
  CHECK_FALSE(held.opening());
  CHECK_FALSE(held.saving());
}

TEST_CASE("the last file asked for is the one that is opened",
          "[app][sessions]") {
  SavedRig rig;
  const auto other = rig.files / "other.movs";
  add_run(rig, "a.nc");
  REQUIRE(rig.save(other));
  REQUIRE(rig.sessions->start_new());
  Gate gate;
  Sessions held{rig.services(gate.on_step("build"))};
  rig.sessions = &held;
  REQUIRE(held.open(rig.path));
  REQUIRE(mov::test::drive_until([&] { return gate.reached() == 1; }, 30s));
  REQUIRE(held.open(other));
  CHECK(held.opening());
  REQUIRE(rig.turn());
  // Its read waits for the one before, which can hold a large session.
  CHECK(gate.reached() == 1);
  gate.let_go();
  REQUIRE(rig.settle());
  CHECK(held.file() == app::SessionFileState{app::SavedIn{.path = other}});
  CHECK(rig.state->projectLayers()->count() == 1);
  CHECK_FALSE(rig.told("Opened ivan.movs"));
}

TEST_CASE("an open that is cancelled takes the one that waits with it",
          "[app][sessions]") {
  SavedRig rig;
  Gate gate;
  Sessions held{rig.services(gate.on_step("build"))};
  rig.sessions = &held;
  REQUIRE(held.open(rig.path));
  REQUIRE(mov::test::drive_until([&] { return gate.reached() == 1; }, 30s));
  REQUIRE(held.open(rig.path));
  held.cancel();
  CHECK_FALSE(held.opening());
  gate.let_go();
  REQUIRE(pool_is_idle());
  REQUIRE(rig.settle());
  CHECK(rig.state->projectLayers()->count() == 0);
  CHECK_FALSE(held.has_file());
}

// ---- A save -----------------------------------------------------------------

TEST_CASE("what is changed while a session is saved is not saved",
          "[app][sessions]") {
  SavedRig rig;
  add_run(rig, "a.nc");
  const auto path = rig.files / "one.movs";
  Gate gate;
  Sessions held{rig.services(gate.on_step("convert"))};
  rig.sessions = &held;
  REQUIRE(held.save_as(path) == Sessions::SaveStart::started);
  REQUIRE(mov::test::drive_until([&] { return gate.reached() == 1; }, 30s));
  add_run(rig, "b.nc");
  gate.let_go();
  REQUIRE(rig.settle());
  CHECK(held.has_file());
  CHECK(held.changed());
  CHECK(layers_in(path) == 1);
}

TEST_CASE("a save that is cancelled leaves the file and the changes",
          "[app][sessions]") {
  SavedRig rig;
  const std::string before = mov::test::read_bytes(rig.path);
  add_run(rig, "a.nc");
  Gate gate;
  Sessions held{rig.services(gate.on_step("write"))};
  rig.sessions = &held;
  std::vector<Sessions::End> ends;
  QObject::connect(&held, &Sessions::saveEnded, &held,
                   [&](Sessions::End end) { ends.push_back(end); });
  REQUIRE(held.save_as(rig.path) == Sessions::SaveStart::started);
  REQUIRE(mov::test::drive_until([&] { return gate.reached() == 1; }, 30s));
  held.cancel();
  // At once, whatever keeps the task.
  CHECK_FALSE(held.saving());
  CHECK(ends == std::vector{Sessions::End::failed});
  CHECK(rig.toasts() == std::vector<std::string>{"Cancelling…"});
  held.cancel();
  gate.let_go();
  REQUIRE(mov::test::drive_until(
      [&] { return rig.told("ivan.movs was not saved"); }, 30s));
  CHECK(ends == std::vector{Sessions::End::failed});
  CHECK(mov::test::read_bytes(rig.path) == before);
  CHECK(held.changed());
  CHECK_FALSE(held.has_file());
}

TEST_CASE("a save that is cancelled too late has saved", "[app][sessions]") {
  mov::test::GlobalPool pool{1};
  SavedRig rig;
  add_run(rig, "a.nc");
  const auto path = rig.files / "one.movs";
  Sessions& sessions = *rig.sessions;
  std::vector<Sessions::End> ends;
  QObject::connect(&sessions, &Sessions::saveEnded, &sessions,
                   [&](Sessions::End end) { ends.push_back(end); });
  // Written in save_as() itself, it would be told there.
  pool.hold(1);
  REQUIRE(sessions.save_as(path) == Sessions::SaveStart::started);
  pool.release();
  // The loop does not run: the file is there, and nobody here knows.
  const auto give_up = std::chrono::steady_clock::now() + 30s;
  while (not std::filesystem::exists(path) and
         std::chrono::steady_clock::now() < give_up) {
    std::this_thread::yield();
  }
  sessions.cancel();
  CHECK(ends == std::vector{Sessions::End::failed});
  REQUIRE(
      mov::test::drive_until([&] { return rig.told("Saved one.movs"); }, 30s));
  CHECK(sessions.file() == app::SessionFileState{app::SavedIn{.path = path}});
  CHECK_FALSE(sessions.changed());
  CHECK(ends == std::vector{Sessions::End::failed});
}

TEST_CASE("a session that goes while the pool works for it",
          "[app][sessions]") {
  SavedRig rig;
  const std::string before = mov::test::read_bytes(rig.path);
  const bool opens = GENERATE(true, false);
  CAPTURE(opens);
  Gate gate;
  auto held = std::make_unique<Sessions>(rig.services(gate.on_step()));
  if (opens) {
    REQUIRE(held->open(rig.path));
  } else {
    REQUIRE(held->save_as(rig.path) == Sessions::SaveStart::started);
  }
  REQUIRE(mov::test::drive_until([&] { return gate.reached() == 1; }, 30s));
  held.reset();
  gate.let_go();
  REQUIRE(pool_is_idle());
  REQUIRE(rig.settle());
  CHECK(rig.state->projectLayers()->count() == 0);
  CHECK(mov::test::read_bytes(rig.path) == before);
}

// ---- Answers ----------------------------------------------------------------

TEST_CASE("an answer to the session before is not the new one's",
          "[app][sessions]") {
  // Of a new session, whose station's data come once this one is there.
  SavedRig rig;
  rig.state->selection()->select(buoy());
  rig.time.advance(0ms);
  REQUIRE(rig.state->details()->kind() == app::Details::Kind::Loading);
  const mov::test::GlobalPool pool{1};
  rig.open(rig.path);
  REQUIRE(pool_is_idle());
  REQUIRE(rig.settle());
  CHECK(rig.state->selection()->station() == pensacola());
  CHECK(rig.state->details()->has_chart());
  CHECK_FALSE(rig.sessions->changed());
}

TEST_CASE("a save keeps the answers of the stations that wait for others",
          "[app][sessions]") {
  const mov::test::ScratchDir dir;
  const auto path = dir / "ivan.movs";
  {
    SessionRig rig;
    rig.fill();
    REQUIRE(rig.save(path));
  }
  const auto stations = [](const std::filesystem::path& at) {
    const auto read = io::read_session(at, {});
    REQUIRE(read.has_value());
    return read->value.answers.size();
  };
  // The gauge is shown in the datum of the run beside it, and compared in its
  // own: two questions.
  REQUIRE(stations(path) == 3);

  SessionRig rig{mov::test::providers::hang};
  rig.open(path);
  const auto again = dir / "again.movs";
  SECTION("over another range") {
    rig.state->query()->chooseRange(2);
    rig.time.advance(0ms);
    REQUIRE(rig.state->details()->kind() == app::Details::Kind::Loading);
    REQUIRE(rig.sessions->save_as(again) == Sessions::SaveStart::started);
    REQUIRE(mov::test::drive_until([&] { return not rig.sessions->saving(); },
                                   30s));
    CHECK(stations(again) == 3);
  }
  SECTION("but none of a station that is shown no more") {
    // A station that waits is no reason to keep those of others.
    rig.state->comparePanel()->clear();
    rig.state->selection()->select(buoy());
    rig.time.advance(0ms);
    REQUIRE(rig.sessions->save_as(again) == Sessions::SaveStart::started);
    REQUIRE(mov::test::drive_until([&] { return not rig.sessions->saving(); },
                                   30s));
    const auto read = io::read_session(again, {});
    REQUIRE(read.has_value());
    CHECK(read->value.answers.size() == 1);
  }
}

TEST_CASE("the stations that a file compares share the few requests",
          "[app][sessions]") {
  // Observed, or what Compare shows of a run, for which no more is asked.
  const int measure = GENERATE(0, 3, 4);
  CAPTURE(measure);
  const mov::test::ScratchDir dir;
  const auto path = dir / "long.movs";
  // Two that measure each six minutes.
  const auto install = [](SessionRig& rig) {
    rig.state->stationLayers()->install<Coops>(
        layer_of<Coops>(catalog_of<Coops>(catalog_text("noaa_coops", R"(
{"id": "8729840", "name": "Pensacola", "lon": -87.2112, "lat": 30.4044,
 "coops": {"observed": ["six_minute"], "predictions": "any_interval"}},
{"id": "8735180", "name": "Dauphin Island", "lon": -88.075, "lat": 30.25,
 "coops": {"observed": ["six_minute"], "predictions": "any_interval"}})"))));
  };
  {
    SessionRig rig{mov::test::providers::hang};
    install(rig);
    rig.state->query()->setCustomRange(1'546'300'800'000, 1'577'836'800'000);
    rig.state->compare().set().add(pensacola());
    rig.state->compare().set().add(ref<Coops>("8735180"));
    add_run(rig, "run.nc");
    rig.state->projectLayers()->setModel(0, true);
    rig.state->comparePanel()->setMeasureIndex(measure);
    REQUIRE(rig.sessions->save_as(path) == Sessions::SaveStart::started);
    REQUIRE(mov::test::drive_until([&] { return not rig.sessions->saving(); },
                                   30s));
  }
  SessionRig rig{mov::test::providers::hang};
  install(rig);
  REQUIRE(rig.sessions->open(path));
  app::ComparePanel& panel = *rig.state->comparePanel();
  const auto action = [&panel](int row) {
    return panel.data(panel.index(row), app::ComparePanel::ActionRole)
        .value<app::ComparePanel::RowAction>();
  };
  // A year of each is 24 requests, and there are 30.
  using enum app::ComparePanel::RowAction;
  REQUIRE(
      mov::test::drive_until([&] { return not rig.sessions->opening(); }, 30s));
  // No data were compared over the range yet, so it settles first.
  rig.time.advance(1s);
  REQUIRE(mov::test::drive_until(
      [&] {
        rig.time.advance(0ms);
        return panel.count() == 2 and action(0) == Cancel and action(1) == Load;
      },
      30s));
  CHECK(panel.measureIndex() == measure);
  REQUIRE(rig.turn());
  CHECK(std::ranges::none_of(rig.fake.log->urls(), [](const QString& url) {
    return url.contains(QStringLiteral("8735180"));
  }));
  panel.retry(1);
  CHECK(mov::test::drive_until(
      [&] {
        rig.time.advance(0ms);
        return action(1) == Cancel;
      },
      30s));
}

TEST_CASE("a file cannot have thousands of requests sent", "[app][sessions]") {
  const mov::test::ScratchDir dir;
  const auto path = dir / "long.movs";
  const auto range = [](app::Query& query) {
    // Ten years, which the user asked for: 120 months of a gauge.
    query.setCustomRange(1'262'304'000'000, 1'577'836'800'000);
  };
  // settle() would wait for what hangs.
  const auto save = [](SessionRig& rig, const std::filesystem::path& to) {
    return rig.sessions->save_as(to) == Sessions::SaveStart::started and
           mov::test::drive_until([&] { return not rig.sessions->saving(); },
                                  30s);
  };
  {
    SessionRig rig{mov::test::providers::hang};
    rig.state->selection()->select(pensacola());
    range(*rig.state->query());
    REQUIRE(save(rig, path));
  }
  SessionRig rig{mov::test::providers::hang};
  rig.open(path);
  CHECK(rig.told("Opened long.movs"));
  CHECK(rig.sent() == 0);
  const app::Details& details = *rig.state->details();
  REQUIRE(details.kind() == app::Details::Kind::HeldBack);
  CHECK(details.canRetry());
  // The range is the one that was saved.
  const auto again = dir / "again.movs";
  REQUIRE(save(rig, again));
  const auto first = io::read_session(path, {});
  const auto second = io::read_session(again, {});
  REQUIRE((first.has_value() and second.has_value()));
  CHECK(second->value.view.range == first->value.view.range);

  SECTION("until the user asks") {
    rig.state->details()->retry();
    CHECK(details.kind() == app::Details::Kind::Loading);
  }
  SECTION("until the user selects it") {
    rig.state->selection()->clear();
    rig.state->selection()->select(pensacola());
    CHECK(details.kind() == app::Details::Kind::Loading);
  }
  rig.time.advance(0ms);
  CHECK(mov::test::drive_until([&] { return rig.sent() > 0; }, 30s));
}
