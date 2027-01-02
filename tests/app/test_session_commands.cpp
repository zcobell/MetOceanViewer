// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The commands New, Open, Save and Save as, what is asked before unsaved work
// is lost, at a quit too, and the list of recent sessions.

#include <QChar>
#include <QMetaObject>
#include <QObject>
#include <QStandardPaths>
#include <QString>
#include <QStringList>
#include <QThreadPool>
#include <QUrl>
#include <algorithm>
#include <atomic>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <chrono>
#include <cstddef>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#include "export_test_support.hpp"
#include "mov/app/add_data.hpp"
#include "mov/app/app_state.hpp"
#include "mov/app/notification_list_model.hpp"
#include "mov/app/project_layer_list_model.hpp"
#include "mov/app/quit_guard.hpp"
#include "mov/app/recent_sessions.hpp"
#include "mov/app/selection.hpp"
#include "mov/app/session_commands.hpp"
#include "mov/app/session_question.hpp"
#include "mov/app/sessions.hpp"
#include "mov/app/settings_store.hpp"
#include "mov/io/session.hpp"
#include "mov/test/file_text.hpp"
#include "mov/test/fixture.hpp"
#include "mov/test/global_pool.hpp"
#include "mov/view/add_data.hpp"
#include "mov/view/settings.hpp"
#include "project_layer_fixtures.hpp"
#include "session_rig.hpp"

namespace {

namespace app = mov::app;
namespace io = mov::io;
using app::SessionCommands;
using namespace mov::test::app;
using Kind = app::SessionQuestion::Kind;
using Wish = app::SessionQuestion::WishKind;

[[nodiscard]] QString name_in(const QUrl& file) {
  return QString::fromStdU16String(path_of(file).filename().u16string());
}

/// The commands, and what they ask of the window.
struct Rig : SessionRig {
  Rig() { watch(*commands, *guard); }

  void watch(const SessionCommands& of, app::QuitGuard& at_quit) {
    QObject::connect(&of, &SessionCommands::saveFileRequested, &of,
                     [this](const QUrl& file) { proposed.push_back(file); });
    QObject::connect(&at_quit, &app::QuitGuard::quitAgreed, &at_quit,
                     [this, quit = &at_quit] {
                       ++quits;
                       // The window closes, which asks once more.
                       quits_freely = quits_freely and quit->requestQuit();
                     });
  }

  [[nodiscard]] app::ProjectLayerListModel& layers() const {
    return *state->projectLayers();
  }
  /// Something to lose.
  void add_layer() const {
    add_table(layers(), run_table(), QStringLiteral("run.nc"));
  }
  /// A session of one layer in a file, with a change since.
  std::filesystem::path changed_since() {
    const auto path = files / "ivan.movs";
    add_layer();
    REQUIRE(save(path));
    layers().rename(app::LayerKey{layers().layers()[0].id},
                    QStringLiteral("since"));
    return path;
  }
  /// The file of a session with two layers.
  std::filesystem::path other_file() {
    const auto path = files / "other.movs";
    add_layer();
    add_layer();
    REQUIRE(save(path));
    REQUIRE(sessions->start_new());
    return path;
  }
  /// The question that is open.
  [[nodiscard]] std::optional<Kind> question() const {
    return commands->asking() ? std::optional{commands->question().kind}
                              : std::nullopt;
  }
  [[nodiscard]] std::vector<Wish> asked() const {
    return commands->asking() ? std::vector{commands->question().wish}
                              : std::vector<Wish>{};
  }
  /// The command of `wish`: `other` is what Open opens.
  void ask_for(Wish wish, const std::filesystem::path& other) const {
    switch (wish) {
      case Wish::StartNew:
        commands->startNew();
        break;
      case Wish::Open:
        commands->open(other);
        break;
      case Wish::Quit:
        CHECK(not guard->requestQuit());
        break;
      case Wish::Nothing:
        break;
    }
  }

  SessionCommands* commands = state->sessionCommands();
  app::RecentSessions* recent = state->recentSessions();
  app::QuitGuard* guard = state->quitGuard();
  std::vector<QUrl> proposed;
  int quits = 0;
  bool quits_freely = true;
};

/// The name of the first layer in the file.
[[nodiscard]] std::string first_layer(const std::filesystem::path& path) {
  auto read = io::read_session(path, {});
  REQUIRE(read.has_value());
  REQUIRE_FALSE(read->value.work.layers.empty());
  return std::string{read->value.work.layers[0].name.view()};
}

}  // namespace

TEST_CASE("nothing is asked while there is nothing to lose",
          "[app][session_commands]") {
  Rig rig;
  const auto other = rig.other_file();
  // A look around is no work.
  rig.state->selection()->select(pensacola());
  REQUIRE(rig.settle());
  CHECK(rig.guard->requestQuit());
  rig.commands->startNew();
  CHECK_FALSE(rig.commands->asking());
  CHECK_FALSE(rig.state->selection()->active());
  rig.commands->open(other);
  CHECK_FALSE(rig.commands->asking());
  REQUIRE(rig.settle());
  CHECK(rig.layers().count() == 2);
  // As it is in its file.
  CHECK(rig.guard->requestQuit());
  rig.commands->startNew();
  CHECK_FALSE(rig.commands->asking());
  CHECK(rig.layers().count() == 0);
}

TEST_CASE("New, Open and Quit ask before unsaved work is lost",
          "[app][session_commands]") {
  Rig rig;
  const auto other = rig.other_file();
  const auto path = rig.changed_since();
  int told = 0;
  QObject::connect(rig.commands, &SessionCommands::questionChanged,
                   rig.commands, [&] { ++told; });
  const Wish wish = GENERATE(Wish::StartNew, Wish::Open, Wish::Quit);
  CAPTURE(wish);
  // What was asked for is done, and only that.
  const auto done = [&] {
    return rig.quits == (wish == Wish::Quit ? 1 : 0) and rig.quits_freely and
           rig.layers().count() ==
               (wish == Wish::StartNew ? 0 : (wish == Wish::Open ? 2 : 1));
  };
  const auto stayed = [&] {
    return rig.quits == 0 and rig.layers().count() == 1 and
           rig.layers().layers()[0].name == QStringLiteral("since");
  };
  rig.ask_for(wish, other);
  REQUIRE(rig.question() == Kind::SaveFirst);
  CHECK(told == 1);
  CHECK(rig.commands->question().wish == wish);
  CHECK(rig.commands->question().fileName == "ivan.movs");
  CHECK(rig.commands->question().wishFileName ==
        (wish == Wish::Open ? QStringLiteral("other.movs") : QString{}));
  CHECK_FALSE(rig.commands->question().needsFile);
  CHECK(stayed());

  SECTION("Cancel") {
    rig.commands->giveUp(Kind::SaveFirst);
    CHECK(rig.asked().empty());
    REQUIRE(rig.settle());
    CHECK(stayed());
    // It is forgotten: a save later on does not bring it back.
    rig.commands->save();
    REQUIRE(rig.settle());
    CHECK(stayed());
  }
  SECTION("Don't save") {
    rig.commands->discard();
    CHECK(rig.asked().empty());
    REQUIRE(rig.settle());
    CHECK(done());
    CHECK(first_layer(path) == "run.nc");
  }
  SECTION("Save") {
    rig.commands->saveFirst();
    CHECK(rig.asked().empty());
    CHECK(rig.proposed.empty());
    REQUIRE(rig.settle());
    REQUIRE(rig.settle());  // an open begins as the save ends
    CHECK(done());
    CHECK(first_layer(path) == "since");
  }
  // An answer to a question that is not open does nothing.
  const int quits = rig.quits;
  const int layers = rig.layers().count();
  rig.commands->saveFirst();
  rig.commands->discard();
  rig.commands->replace();
  rig.commands->giveUp(Kind::SaveFirst);
  REQUIRE(rig.settle());
  CHECK(rig.quits == quits);
  CHECK(rig.layers().count() == layers);
}

TEST_CASE("a session without a file is asked where to go",
          "[app][session_commands]") {
  Rig rig;
  rig.add_layer();
  rig.commands->startNew();
  REQUIRE(rig.question() == Kind::SaveFirst);
  CHECK(rig.commands->question().needsFile);
  CHECK(rig.commands->question().fileName.isEmpty());
  rig.commands->saveFirst();
  CHECK_FALSE(rig.commands->asking());
  REQUIRE(rig.proposed.size() == 1);
  CHECK(rig.proposed[0].isLocalFile());
  CHECK(name_in(rig.proposed[0]) == "Untitled.movs");
  CHECK(rig.layers().count() == 1);

  SECTION("which is answered") {
    rig.commands->saveTo(url_of(rig.files / "a.movs"));
    REQUIRE(rig.settle());
    CHECK(rig.layers().count() == 0);
    CHECK(first_layer(rig.files / "a.movs") == "run.nc");
  }
  SECTION("or dismissed, which ends what was asked for") {
    rig.commands->saveDismissed();
    CHECK(rig.layers().count() == 1);
    rig.commands->saveAs();
    rig.commands->saveTo(url_of(rig.files / "a.movs"));
    REQUIRE(rig.settle());
    CHECK(rig.layers().count() == 1);
  }
  SECTION("or with what is no file of this computer") {
    rig.commands->saveTo(QUrl{QStringLiteral("https://example.com/a.movs")});
    CHECK(rig.told("The session was not saved"));
    CHECK(rig.layers().count() == 1);
  }
}

TEST_CASE("a save that fails ends what waited for it",
          "[app][session_commands]") {
  Rig rig;
  const auto other = rig.other_file();
  rig.add_layer();
  const Wish wish = GENERATE(Wish::StartNew, Wish::Open, Wish::Quit);
  CAPTURE(wish);
  rig.ask_for(wish, other);
  rig.commands->saveFirst();
  const bool cancelled = GENERATE(true, false);
  CAPTURE(cancelled);
  if (cancelled) {
    mov::test::GlobalPool pool{1};
    pool.hold(1);
    rig.commands->saveTo(url_of(rig.files / "a.movs"));
    REQUIRE(rig.sessions->saving());
    rig.sessions->cancel();
    pool.release();
    REQUIRE(rig.settle());
  } else {
    rig.commands->saveTo(url_of(rig.files / "gone/a.movs"));
    REQUIRE(rig.settle());
  }
  CHECK(mov::test::drive_until([&] { return rig.told("a.movs was not saved"); },
                               std::chrono::seconds{30}));
  CHECK_FALSE(rig.commands->asking());
  // One that works later on is only a save.
  rig.commands->saveAs();
  rig.commands->saveTo(url_of(rig.files / "b.movs"));
  REQUIRE(rig.settle());
  CHECK(rig.layers().count() == 1);
  CHECK(rig.quits == 0);
}

TEST_CASE("a full disk at Quit keeps the application",
          "[app][session_commands]") {
  Rig rig;
  rig.add_layer();
  app::Sessions sessions{rig.services([](const char* step) {
    if (std::string_view{step} == "write") {
      throw std::system_error{
          std::make_error_code(std::errc::no_space_on_device)};
    }
  })};
  rig.sessions = &sessions;
  SessionCommands commands{sessions, *rig.recent, *rig.state->notifications()};
  app::QuitGuard guard{*rig.state->fileSaver(), commands};
  rig.watch(commands, guard);
  CHECK_FALSE(guard.requestQuit());
  commands.saveFirst();
  commands.saveTo(url_of(rig.files / "a.movs"));
  REQUIRE(rig.settle());
  CHECK(rig.quits == 0);
  CHECK(rig.told("a.movs was not saved"));
  CHECK_FALSE(std::filesystem::exists(rig.files / "a.movs"));
  CHECK(rig.layers().count() == 1);
  // And it asks again.
  CHECK_FALSE(guard.requestQuit());
  CHECK(commands.asking());
}

TEST_CASE("what is asked for while a session is saved waits for that",
          "[app][session_commands]") {
  Rig rig;
  const auto other = rig.other_file();
  rig.changed_since();
  mov::test::GlobalPool pool{1};
  pool.hold(1);
  rig.commands->save();
  REQUIRE(rig.sessions->saving());
  const auto finish = [&] {
    pool.release();
    REQUIRE(rig.settle());
    REQUIRE(rig.settle());
  };

  SECTION("without a question") {
    rig.commands->startNew();
    CHECK(rig.asked().empty());
    CHECK(rig.layers().count() == 1);
    finish();
    CHECK(rig.layers().count() == 0);
    CHECK(first_layer(rig.files / "ivan.movs") == "since");
  }
  SECTION("but for what was done meanwhile") {
    CHECK_FALSE(rig.guard->requestQuit());
    CHECK(rig.asked().empty());
    rig.layers().setLineStyle(0, 2);
    finish();
    CHECK(rig.quits == 0);
    CHECK(rig.asked() == std::vector{Wish::Quit});
  }
  SECTION("and the last wish counts") {
    rig.commands->open(other);
    CHECK_FALSE(rig.guard->requestQuit());
    finish();
    CHECK(rig.quits == 1);
    CHECK(rig.quits_freely);
    CHECK(rig.layers().count() == 1);
  }
}

TEST_CASE("what waited for a save that fails goes on, and asks",
          "[app][session_commands]") {
  Rig rig;
  const auto other = rig.other_file();
  rig.changed_since();
  const Wish wish = GENERATE(Wish::StartNew, Wish::Open, Wish::Quit);
  CAPTURE(wish);
  {
    mov::test::GlobalPool pool{1};
    pool.hold(1);
    rig.commands->save();
    REQUIRE(rig.sessions->saving());
    rig.ask_for(wish, other);
    // It did not ask for the save: only the save is given up.
    rig.sessions->cancel();
    pool.release();
    REQUIRE(rig.settle());
  }
  CHECK(rig.question() == Kind::SaveFirst);
  CHECK(rig.asked() == std::vector{wish});
  CHECK(rig.quits == 0);
  CHECK(rig.layers().count() == 1);
}

TEST_CASE("a save file that is dismissed does not end what it is not for",
          "[app][session_commands]") {
  Rig rig;
  rig.changed_since();
  rig.commands->saveAs();
  mov::test::GlobalPool pool{1};
  pool.hold(1);
  rig.commands->save();
  rig.commands->startNew();
  rig.commands->saveDismissed();
  pool.release();
  REQUIRE(rig.settle());
  CHECK(rig.layers().count() == 0);
}

TEST_CASE("nor what has its save being written", "[app][session_commands]") {
  Rig rig;
  rig.changed_since();
  const bool accepted = GENERATE(true, false);
  CAPTURE(accepted);
  CHECK_FALSE(rig.guard->requestQuit());
  mov::test::GlobalPool pool{1};
  pool.hold(1);
  rig.commands->saveFirst();
  REQUIRE(rig.sessions->saving());
  rig.commands->saveAs();
  if (accepted) {
    rig.commands->saveTo(url_of(rig.files / "a.movs"));
    CHECK(rig.told("A session is being saved"));
  } else {
    rig.commands->saveDismissed();
  }
  pool.release();
  REQUIRE(rig.settle());
  CHECK(rig.quits == 1);
  CHECK_FALSE(rig.sessions->changed());
}

// As on a disk of the network that does not answer.
TEST_CASE("a save that hangs and is cancelled holds nothing up",
          "[app][session_commands]") {
  Rig rig;
  const auto other = rig.other_file();
  const auto path = rig.changed_since();
  Gate gate;
  // Only the first save hangs.
  app::Sessions sessions{rig.services(
      [hang = gate.on_step("write"),
       hangs = std::make_shared<std::atomic<bool>>(true)](const char* step) {
        if (std::string_view{step} == "write" and hangs->exchange(false)) {
          hang(step);
        }
      })};
  rig.sessions = &sessions;
  SessionCommands commands{sessions, *rig.recent, *rig.state->notifications()};
  app::QuitGuard guard{*rig.state->fileSaver(), commands};
  rig.watch(commands, guard);
  rig.commands = &commands;
  rig.guard = &guard;
  rig.commands->saveTo(url_of(path));
  REQUIRE(mov::test::drive_until([&] { return gate.reached() == 1; },
                                 std::chrono::seconds{30}));

  SECTION("what waited for it goes on") {
    const Wish wish = GENERATE(Wish::StartNew, Wish::Open, Wish::Quit);
    CAPTURE(wish);
    rig.ask_for(wish, other);
    CHECK_FALSE(rig.commands->asking());
    sessions.cancel();
    CHECK(rig.told("Cancelling…"));
    REQUIRE(rig.asked() == std::vector{wish});
    rig.commands->discard();
    REQUIRE(rig.settle());
    CHECK(rig.quits == (wish == Wish::Quit ? 1 : 0));
    CHECK(rig.layers().count() ==
          (wish == Wish::StartNew ? 0 : (wish == Wish::Open ? 2 : 1)));
  }
  SECTION("and it replaces nothing that was saved after it") {
    sessions.cancel();
    rig.layers().rename(app::LayerKey{rig.layers().layers()[0].id},
                        QStringLiteral("later"));
    rig.commands->saveTo(url_of(path));
    REQUIRE(rig.settle());
    CHECK(rig.told("Saved ivan.movs"));
    CHECK(first_layer(path) == "later");
    gate.let_go();
    REQUIRE(mov::test::drive_until(
        [] { return QThreadPool::globalInstance()->activeThreadCount() == 0; },
        std::chrono::seconds{30}));
    REQUIRE(rig.turn());
    CHECK(first_layer(path) == "later");
    CHECK_FALSE(sessions.changed());
    CHECK(rig.told("Saved ivan.movs"));
  }
}

TEST_CASE("files that are still being added are asked about",
          "[app][session_commands]") {
  Rig rig;
  const auto other = rig.other_file();
  app::AddData& add = *rig.state->addData();
  const auto add_one = [&] {
    const auto count = add.files()->files().size();
    add.addFiles({url_of(mov::test::fixture("io/hwm/hwm_header.csv"))});
    REQUIRE(mov::test::drive_until(
        [&] {
          const auto& files = add.files()->files();
          return files.size() == count + 1 and
                 files.back().status == mov::view::AddStatus::needs_options;
        },
        std::chrono::seconds{30}));
  };
  const auto waiting = [&add] {
    return std::ranges::count(add.files()->files(),
                              mov::view::AddStatus::needs_options,
                              [](const auto& file) { return file.status; });
  };
  add_one();

  SECTION("alone: there is nothing to save") {
    rig.commands->open(other);
    REQUIRE(rig.question() == Kind::DropFiles);
    CHECK(rig.commands->question().addingFiles == 1);
    rig.commands->saveFirst();
    rig.commands->giveUp(Kind::SaveFirst);
    REQUIRE(rig.question() == Kind::DropFiles);

    SECTION("Cancel") {
      rig.commands->giveUp(Kind::DropFiles);
      CHECK(rig.asked().empty());
      CHECK(waiting() == 1);
      CHECK_FALSE(rig.sessions->opening());
    }
    SECTION("Open anyway") {
      rig.commands->discard();
      REQUIRE(rig.settle());
      CHECK(rig.layers().count() == 2);
      CHECK(waiting() == 0);
    }
    SECTION("Open anyway, with one more since") {
      add_one();
      rig.commands->discard();
      CHECK(rig.question() == Kind::DropFiles);
      CHECK(rig.commands->question().addingFiles == 2);
      CHECK(waiting() == 2);
    }
  }
  SECTION("with changes") {
    rig.add_layer();
    rig.commands->startNew();
    REQUIRE(rig.question() == Kind::SaveFirst);
    CHECK(rig.commands->question().addingFiles == 1);
    // The save is without them, as the question said: none follows.
    rig.commands->saveFirst();
    rig.commands->saveTo(url_of(rig.files / "a.movs"));
    REQUIRE(rig.settle());
    CHECK(rig.asked().empty());
    CHECK(rig.layers().count() == 0);
    CHECK(waiting() == 0);
  }
  SECTION("at a quit or a log out") {
    const bool log_out = GENERATE(false, true);
    CAPTURE(log_out);
    const bool may_go =
        log_out ? rig.guard->request_log_out() : rig.guard->requestQuit();
    CHECK_FALSE(may_go);
    CHECK(rig.question() == Kind::DropFiles);
    rig.commands->discard();
    CHECK(rig.quits == 1);
    CHECK(rig.quits_freely);
  }
}

TEST_CASE("a quit that was agreed to is not one that comes later",
          "[app][session_commands]") {
  Rig rig;
  rig.add_layer();
  CHECK_FALSE(rig.guard->requestQuit());
  rig.commands->discard();
  REQUIRE(rig.quits == 1);
  // The window closes.
  CHECK(rig.guard->requestQuit());
  // It did not: something else kept it, and the user went on.
  rig.layers().setLineStyle(0, 2);
  CHECK_FALSE(rig.guard->requestQuit());
  CHECK(rig.asked() == std::vector{Wish::Quit});
  rig.commands->giveUp(Kind::SaveFirst);
  CHECK(rig.quits == 1);
}

TEST_CASE("another wish takes the place of the one that is asked about",
          "[app][session_commands]") {
  Rig rig;
  rig.add_layer();
  rig.commands->startNew();
  CHECK_FALSE(rig.guard->requestQuit());
  CHECK(rig.asked() == std::vector{Wish::Quit});
  rig.commands->discard();
  CHECK(rig.quits == 1);
  CHECK(rig.layers().count() == 1);
}

TEST_CASE("what is done while a session is read is asked about",
          "[app][session_commands]") {
  Rig rig;
  const auto other = rig.other_file();
  {
    mov::test::GlobalPool pool{1};
    pool.hold(1);
    rig.commands->open(other);
    REQUIRE(rig.sessions->opening());
    rig.add_layer();
    pool.release();
    REQUIRE(rig.settle());
  }
  CHECK(rig.layers().count() == 1);
  CHECK(rig.asked() == std::vector{Wish::Open});
  CHECK(rig.commands->question().wishFileName == "other.movs");
  rig.commands->discard();
  REQUIRE(rig.settle());
  CHECK(rig.layers().count() == 2);
}

TEST_CASE("Save in the question ends the session's being read",
          "[app][session_commands]") {
  Rig rig;
  const auto other = rig.other_file();
  rig.changed_since();
  mov::test::GlobalPool pool{1};
  pool.hold(1);
  rig.commands->open(other);
  rig.commands->discard();
  REQUIRE(rig.sessions->opening());
  // They agreed to lose the session for the other one, not at a quit.
  CHECK_FALSE(rig.guard->requestQuit());
  rig.commands->saveFirst();
  CHECK_FALSE(rig.sessions->opening());
  pool.release();
  REQUIRE(rig.settle());
  CHECK(rig.quits == 1);
  CHECK(rig.layers().count() == 1);
}

TEST_CASE("a file that another program wrote is asked about at Save",
          "[app][session_commands]") {
  Rig rig;
  const auto path = rig.changed_since();
  std::ofstream{path} << "not ours";
  const bool before_new = GENERATE(true, false);
  CAPTURE(before_new);
  if (before_new) {
    rig.commands->startNew();
    rig.commands->saveFirst();
  } else {
    rig.commands->save();
  }
  REQUIRE(rig.settle());
  REQUIRE(rig.question() == Kind::Replace);
  CHECK(rig.commands->question().wish ==
        (before_new ? Wish::StartNew : Wish::Nothing));
  CHECK(mov::test::read_bytes(path) == "not ours");
  CHECK(rig.layers().count() == 1);

  SECTION("Replace") {
    rig.commands->replace();
    CHECK_FALSE(rig.commands->asking());
    REQUIRE(rig.settle());
    CHECK(first_layer(path) == "since");
    CHECK(rig.layers().count() == (before_new ? 0 : 1));
  }
  SECTION("Cancel") {
    // Of the question that closed before this one opened.
    rig.commands->giveUp(Kind::SaveFirst);
    CHECK(rig.question() == Kind::Replace);
    rig.commands->giveUp(Kind::Replace);
    CHECK_FALSE(rig.commands->asking());
    REQUIRE(rig.settle());
    CHECK(mov::test::read_bytes(path) == "not ours");
    CHECK(rig.layers().count() == 1);
    CHECK(rig.sessions->changed());
  }
}

TEST_CASE("what only waited for a save goes on when Replace is given up",
          "[app][session_commands]") {
  Rig rig;
  const auto path = rig.changed_since();
  std::ofstream{path} << "not ours";
  {
    mov::test::GlobalPool pool{1};
    pool.hold(1);
    rig.commands->save();
    rig.commands->startNew();
    pool.release();
    REQUIRE(rig.settle());
  }
  REQUIRE(rig.question() == Kind::Replace);
  CHECK(rig.asked() == std::vector{Wish::StartNew});
  rig.commands->giveUp(Kind::Replace);
  CHECK(rig.question() == Kind::SaveFirst);
  CHECK(rig.asked() == std::vector{Wish::StartNew});
  CHECK(mov::test::read_bytes(path) == "not ours");
  rig.commands->discard();
  CHECK(rig.layers().count() == 0);
}

TEST_CASE("a session that was opened in part is saved under another name",
          "[app][session_commands]") {
  Rig rig;
  const auto path = rig.files / "newer.movs";
  std::string text = mov::test::read_bytes(
      mov::test::fixture("io/session/full_before_tide.jsonl"));
  const auto put = [&text](std::string_view old, std::string_view with) {
    const auto at = text.find(old);
    REQUIRE(at != std::string::npos);
    text.replace(at, old.size(), with);
  };
  put(R"("of":"model_minus_observed")", R"("of":"spectrum")");
  put(R"("version":"1.0")", R"("version":"1.2")");
  std::ofstream{path, std::ios::binary} << text;
  rig.commands->openFile(url_of(path));
  REQUIRE(rig.settle());
  REQUIRE(rig.sessions->has_file());
  CHECK(rig.commands->title() == "newer.movs");
  rig.commands->save();
  REQUIRE(rig.proposed.size() == 1);
  CHECK(path_of(rig.proposed[0]) == rig.files / "newer copy.movs");
}

TEST_CASE("a session is proposed where the last one was",
          "[app][session_commands]") {
  Rig rig;
  rig.commands->saveAs();
  REQUIRE(rig.proposed.size() == 1);
  CHECK(path_of(rig.proposed[0]) ==
        std::filesystem::path{
            QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation)
                .toStdU16String()} /
            "Untitled.movs");
  rig.proposed.clear();
  rig.changed_since();
  rig.commands->saveAs();
  REQUIRE(rig.proposed.size() == 1);
  CHECK(path_of(rig.proposed[0]) == rig.files / "ivan.movs");
  REQUIRE(rig.sessions->start_new());
  rig.commands->saveAs();
  CHECK(path_of(rig.proposed.back()) == rig.files / "Untitled.movs");
}

TEST_CASE("the title says which session it is and whether it is saved",
          "[app][session_commands]") {
  Rig rig;
  QStringList titles;
  QObject::connect(
      rig.commands, &SessionCommands::titleChanged, rig.commands, [&] {
        if (titles.isEmpty() or titles.back() != rig.commands->title()) {
          titles.push_back(rig.commands->title());
        }
      });
  CHECK(rig.commands->title().isEmpty());
  rig.add_layer();
  REQUIRE(rig.settle());
  // A mark that turns the text after it around.
  REQUIRE(
      rig.save(rig.files.path() / std::filesystem::path{u8"a\u202Eb.movs"}));
  rig.layers().setLineStyle(0, 2);
  REQUIRE(rig.settle());
  REQUIRE(rig.sessions->start_new());
  CHECK(titles == QStringList{QStringLiteral("Untitled*"),
                              QStringLiteral("a\\u{202E}b.movs"),
                              QStringLiteral("a\\u{202E}b.movs*"), QString{}});
}

namespace {

[[nodiscard]] QStringList names_in(const app::RecentSessions& recent) {
  QStringList out;
  std::ranges::transform(recent.rows(), std::back_inserter(out),
                         &app::RecentSession::name);
  return out;
}

/// Two sessions in files, ivan.movs the last of them, and a count of what the
/// list tells from then on.
struct RecentRig : Rig {
  std::filesystem::path other = other_file();
  std::filesystem::path ivan = changed_since();
  int told_rows = 0;
  QMetaObject::Connection rows =
      QObject::connect(recent, &app::RecentSessions::rowsChanged, recent,
                       [this] { ++told_rows; });
};

}  // namespace

TEST_CASE("the sessions opened and saved last are remembered",
          "[app][session_commands]") {
  CHECK(names_in(*Rig{}.recent).isEmpty());
  const RecentRig rig;
  REQUIRE(names_in(*rig.recent) == QStringList{"ivan.movs", "other.movs"});
  CHECK(rig.settings.current().remembered.recent_sessions ==
        std::vector{rig.ivan, rig.other});
  CHECK(rig.recent->rows()[0].folder.endsWith(
      QString::fromStdU16String(rig.files.path().filename().u16string())));
}

TEST_CASE("a recent session opens, and is the last one then",
          "[app][session_commands]") {
  RecentRig rig;
  const app::RecentSession second = rig.recent->rows()[1];
  // Whatever row it has by then.
  REQUIRE(rig.save(rig.files / "third.movs"));
  rig.layers().setLineStyle(0, 2);
  rig.commands->openRecent(second);
  CHECK(rig.commands->question().wishFileName == "other.movs");
  rig.commands->discard();
  REQUIRE(rig.settle());
  CHECK(rig.layers().count() == 2);
  CHECK(names_in(*rig.recent) ==
        QStringList{"other.movs", "third.movs", "ivan.movs"});
}

TEST_CASE("a session opened or saved again is the last one again",
          "[app][session_commands]") {
  RecentRig rig;
  const bool saved = GENERATE(true, false);
  CAPTURE(saved);
  // As another window of the application may have left them.
  rig.settings.update([&rig](mov::view::UserSettings& settings) {
    settings.remembered.recent_sessions = {rig.other, rig.ivan};
  });
  if (saved) {
    rig.commands->save();
  } else {
    rig.commands->open(rig.ivan);
    rig.commands->discard();
  }
  REQUIRE(rig.settle());
  CHECK(names_in(*rig.recent) == QStringList{"ivan.movs", "other.movs"});
}

TEST_CASE("a recent session whose file is gone says so and stays",
          "[app][session_commands]") {
  RecentRig rig;
  REQUIRE(std::filesystem::remove(rig.other));
  rig.commands->openRecent(rig.recent->rows()[1]);
  rig.commands->discard();
  REQUIRE(rig.settle());
  CHECK(rig.told("other.movs could not be opened"));
  CHECK(rig.layers().count() == 1);
  CHECK(rig.told_rows == 0);
  CHECK(names_in(*rig.recent) == QStringList{"ivan.movs", "other.movs"});
}

TEST_CASE("the list of recent sessions can be cleared",
          "[app][session_commands]") {
  const RecentRig rig;
  rig.recent->clear();
  CHECK(rig.told_rows == 1);
  CHECK(names_in(*rig.recent).isEmpty());
  CHECK(rig.settings.current().remembered.recent_sessions.empty());
}

TEST_CASE("another change of the settings is none of the recent sessions",
          "[app][session_commands]") {
  RecentRig rig;
  rig.settings.update([](mov::view::UserSettings& settings) {
    settings.remembered.first_run_dismissed = true;
  });
  CHECK(rig.told_rows == 0);
}

TEST_CASE("a session that Add data finds is asked about",
          "[app][session_commands]") {
  Rig rig;
  const auto other = rig.other_file();
  rig.add_layer();
  rig.state->addData()->addFiles({url_of(other)});
  REQUIRE(mov::test::drive_until([&] { return rig.commands->asking(); },
                                 std::chrono::seconds{30}));
  CHECK(rig.commands->question().wish == Wish::Open);
  CHECK(rig.commands->question().wishFileName == "other.movs");
  CHECK(rig.layers().count() == 1);
}

TEST_CASE("only a file of this computer is opened", "[app][session_commands]") {
  Rig rig;
  rig.commands->openFile(QUrl{QStringLiteral("https://example.com/a.movs")});
  CHECK_FALSE(rig.sessions->opening());
  CHECK(rig.told("The session could not be opened"));
}

TEST_CASE("a file whose name is no text is refused",
          "[app][session_commands]") {
  Rig rig;
  rig.add_layer();
  const QUrl file = QUrl::fromLocalFile(QStringLiteral("/") +
                                        QChar{char16_t{0xD800}} + ".movs");
  // Else this says nothing.
  REQUIRE_FALSE(file.toLocalFile().isValidUtf16());
  rig.commands->openFile(file);
  CHECK(rig.told("The session could not be opened"));
  CHECK_FALSE(rig.commands->asking());
  rig.commands->startNew();
  rig.commands->saveFirst();
  rig.commands->saveTo(file);
  CHECK(rig.told("The session was not saved"));
  // New ended with it.
  REQUIRE(rig.save(rig.files / "a.movs"));
  CHECK(rig.layers().count() == 1);
}

// The pool can be done before its caller goes on: then the end is told while
// save() has not returned yet, as here.
TEST_CASE("a save that fails at once loses nothing",
          "[app][session_commands]") {
  Rig rig;
  rig.add_layer();
  QObject::connect(
      rig.commands, &SessionCommands::saveFileRequested, rig.commands,
      [&rig] { Q_EMIT rig.sessions->saveEnded(app::Sessions::End::failed); });
  const Wish wish = GENERATE(Wish::StartNew, Wish::Quit);
  CAPTURE(wish);
  rig.ask_for(wish, {});
  rig.commands->saveFirst();
  CHECK(rig.proposed.size() == 1);
  CHECK(rig.quits == 0);
  CHECK(rig.layers().count() == 1);
  // The wish has ended with it.
  REQUIRE(rig.save(rig.files / "a.movs"));
  CHECK(rig.quits == 0);
  CHECK(rig.layers().count() == 1);
}

TEST_CASE("a log out asks before unsaved work is lost, as Quit does",
          "[app][session_commands]") {
  Rig rig;
  const auto path = rig.changed_since();
  int held = 0;
  QObject::connect(rig.guard, &app::QuitGuard::quitHeld, rig.guard,
                   [&held] { ++held; });
  CHECK_FALSE(rig.guard->request_log_out());
  CHECK(held == 1);
  CHECK(rig.quits == 0);
  REQUIRE(rig.question() == Kind::SaveFirst);
  CHECK(rig.commands->question().wish == Wish::Quit);

  SECTION("Save, then it quits") {
    rig.commands->saveFirst();
    REQUIRE(rig.settle());
    CHECK(first_layer(path) == "since");
    CHECK(rig.quits == 1);
  }
  SECTION("Don't save") {
    rig.commands->discard();
    CHECK(first_layer(path) == "run.nc");
    CHECK(rig.quits == 1);
  }
  SECTION("Cancel") {
    rig.commands->giveUp(Kind::SaveFirst);
    CHECK(rig.quits == 0);
    // The next one, of either kind, asks again.
    CHECK_FALSE(rig.guard->requestQuit());
    CHECK(rig.question() == Kind::SaveFirst);
    rig.commands->giveUp(Kind::SaveFirst);
    CHECK_FALSE(rig.guard->request_log_out());
    CHECK(rig.question() == Kind::SaveFirst);
  }
  CHECK(rig.quits_freely);
}

TEST_CASE("a log out with nothing to lose is not held up",
          "[app][session_commands]") {
  Rig rig;
  rig.add_layer();
  REQUIRE(rig.save(rig.files / "a.movs"));
  int held = 0;
  QObject::connect(rig.guard, &app::QuitGuard::quitHeld, rig.guard,
                   [&held] { ++held; });
  CHECK(rig.guard->request_log_out());
  CHECK(rig.asked().empty());
  CHECK(held == 0);
}

TEST_CASE("a log out waits for a save, and asks if that was not enough",
          "[app][session_commands]") {
  Rig rig;
  const auto path = rig.changed_since();
  enum class Ends { saved, cancelled, changed_on_disk, changed_since };
  const Ends ends = GENERATE(Ends::saved, Ends::cancelled,
                             Ends::changed_on_disk, Ends::changed_since);
  CAPTURE(ends);
  // The save may be a wish's, which is over then.
  const bool first = GENERATE(true, false);
  CAPTURE(first);
  if (ends == Ends::changed_on_disk) {
    std::ofstream{path} << "not ours";
  }
  mov::test::GlobalPool pool{1};
  pool.hold(1);
  if (first) {
    rig.commands->startNew();
    rig.commands->saveFirst();
  } else {
    rig.commands->save();
  }
  REQUIRE(rig.sessions->saving());
  CHECK_FALSE(rig.guard->request_log_out());
  CHECK(rig.asked().empty());
  CHECK(rig.quits == 0);
  if (ends == Ends::cancelled) {
    rig.sessions->cancel();
  } else if (ends == Ends::changed_since) {
    rig.layers().setLineStyle(0, 2);
  }
  pool.release();
  REQUIRE(rig.settle());
  CHECK(rig.layers().count() == 1);
  if (ends == Ends::saved) {
    CHECK(rig.asked().empty());
    CHECK(rig.quits == 1);
    CHECK(rig.quits_freely);
    CHECK(first_layer(path) == "since");
  } else {
    CHECK(rig.quits == 0);
    CHECK(rig.asked() == std::vector{Wish::Quit});
    CHECK(rig.question() ==
          (ends == Ends::changed_on_disk ? Kind::Replace : Kind::SaveFirst));
  }
}
