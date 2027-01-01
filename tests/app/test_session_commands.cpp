// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The commands New, Open, Save and Save as, what is asked before unsaved work
// is lost, at a quit too, and the list of recent sessions.

#include <QObject>
#include <QString>
#include <QStringList>
#include <QUrl>
#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <chrono>
#include <cstddef>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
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
#include "mov/app/sessions.hpp"
#include "mov/app/settings_store.hpp"
#include "mov/io/session.hpp"
#include "mov/test/file_text.hpp"
#include "mov/test/fixture.hpp"
#include "mov/test/global_pool.hpp"
#include "mov/test/must.hpp"
#include "mov/view/add_data.hpp"
#include "mov/view/settings.hpp"
#include "project_layer_fixtures.hpp"
#include "session_rig.hpp"

namespace {

namespace app = mov::app;
namespace io = mov::io;
using app::SessionCommands;
using mov::test::must;
using namespace mov::test::app;
using Question = SessionCommands::Question;
using Next = SessionCommands::Next;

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
  void add_layer() {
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
  [[nodiscard]] std::vector<Next> asked() const {
    return commands->question() == Question::NoQuestion
               ? std::vector<Next>{}
               : std::vector{commands->next()};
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
  CHECK(rig.commands->question() == Question::NoQuestion);
  CHECK_FALSE(rig.state->selection()->active());
  rig.commands->open(other);
  CHECK(rig.commands->question() == Question::NoQuestion);
  REQUIRE(rig.settle());
  CHECK(rig.layers().count() == 2);
  // As it is in its file.
  CHECK(rig.guard->requestQuit());
  rig.commands->startNew();
  CHECK(rig.commands->question() == Question::NoQuestion);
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
  const Next next = GENERATE(Next::StartNew, Next::Open, Next::Quit);
  CAPTURE(next);
  // What was asked for is done, and only that.
  const auto done = [&] {
    return rig.quits == (next == Next::Quit ? 1 : 0) and rig.quits_freely and
           rig.layers().count() ==
               (next == Next::StartNew ? 0 : (next == Next::Open ? 2 : 1));
  };
  const auto stayed = [&] {
    return rig.quits == 0 and rig.layers().count() == 1 and
           rig.layers().layers()[0].name == QStringLiteral("since");
  };
  if (next == Next::StartNew) {
    rig.commands->startNew();
  } else if (next == Next::Open) {
    rig.commands->open(other);
  } else {
    CHECK_FALSE(rig.guard->requestQuit());
  }
  REQUIRE(rig.commands->question() == Question::SaveFirst);
  CHECK(told == 1);
  CHECK(rig.commands->next() == next);
  CHECK(rig.commands->fileName() == "ivan.movs");
  CHECK(rig.commands->nextFileName() ==
        (next == Next::Open ? QStringLiteral("other.movs") : QString{}));
  CHECK_FALSE(rig.commands->needsFile());
  CHECK(stayed());

  SECTION("Cancel") {
    rig.commands->giveUp(Question::SaveFirst);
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
  rig.commands->giveUp(Question::SaveFirst);
  REQUIRE(rig.settle());
  CHECK(rig.quits == quits);
  CHECK(rig.layers().count() == layers);
}

TEST_CASE("a session without a file is asked where to go",
          "[app][session_commands]") {
  Rig rig;
  rig.add_layer();
  CHECK(rig.commands->needsFile());
  rig.commands->startNew();
  REQUIRE(rig.commands->question() == Question::SaveFirst);
  CHECK(rig.commands->fileName().isEmpty());
  rig.commands->saveFirst();
  CHECK(rig.commands->question() == Question::NoQuestion);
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
    rig.commands->dropFile();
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
  const Next next = GENERATE(Next::StartNew, Next::Open, Next::Quit);
  CAPTURE(next);
  if (next == Next::StartNew) {
    rig.commands->startNew();
  } else if (next == Next::Open) {
    rig.commands->open(other);
  } else {
    REQUIRE_FALSE(rig.guard->requestQuit());
  }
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
  CHECK(rig.told("a.movs was not saved"));
  CHECK(rig.commands->question() == Question::NoQuestion);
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
  app::QuitGuard guard{*rig.state->fileSaver(), commands, rig.time};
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
  CHECK(commands.question() == Question::SaveFirst);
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
    CHECK(rig.asked() == std::vector{Next::Quit});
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
  const Next next = GENERATE(Next::StartNew, Next::Open, Next::Quit);
  CAPTURE(next);
  {
    mov::test::GlobalPool pool{1};
    pool.hold(1);
    rig.commands->save();
    REQUIRE(rig.sessions->saving());
    if (next == Next::StartNew) {
      rig.commands->startNew();
    } else if (next == Next::Open) {
      rig.commands->open(other);
    } else {
      CHECK_FALSE(rig.guard->requestQuit());
    }
    // It did not ask for the save: only the save is given up.
    rig.sessions->cancel();
    pool.release();
    REQUIRE(rig.settle());
  }
  CHECK(rig.commands->question() == Question::SaveFirst);
  CHECK(rig.asked() == std::vector{next});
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
  rig.commands->dropFile();
  pool.release();
  REQUIRE(rig.settle());
  CHECK(rig.layers().count() == 0);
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
    REQUIRE(rig.commands->question() == Question::DropFiles);
    CHECK(rig.commands->addingFiles() == 1);
    rig.commands->saveFirst();
    rig.commands->giveUp(Question::SaveFirst);
    REQUIRE(rig.commands->question() == Question::DropFiles);

    SECTION("Cancel") {
      rig.commands->giveUp(Question::DropFiles);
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
      CHECK(rig.commands->question() == Question::DropFiles);
      CHECK(rig.commands->addingFiles() == 2);
      CHECK(waiting() == 2);
    }
  }
  SECTION("with changes") {
    rig.add_layer();
    rig.commands->startNew();
    REQUIRE(rig.commands->question() == Question::SaveFirst);
    CHECK(rig.commands->addingFiles() == 1);
    // The save is without them, as the question said: none follows.
    rig.commands->saveFirst();
    rig.commands->saveTo(url_of(rig.files / "a.movs"));
    REQUIRE(rig.settle());
    CHECK(rig.asked().empty());
    CHECK(rig.layers().count() == 0);
    CHECK(waiting() == 0);
  }
  SECTION("at a quit") {
    CHECK_FALSE(rig.guard->requestQuit());
    CHECK(rig.commands->question() == Question::DropFiles);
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
  CHECK(rig.asked() == std::vector{Next::Quit});
  rig.commands->giveUp(Question::SaveFirst);
  CHECK(rig.quits == 1);
}

TEST_CASE("another wish takes the place of the one that is asked about",
          "[app][session_commands]") {
  Rig rig;
  rig.add_layer();
  rig.commands->startNew();
  CHECK_FALSE(rig.guard->requestQuit());
  CHECK(rig.asked() == std::vector{Next::Quit});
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
  CHECK(rig.asked() == std::vector{Next::Open});
  CHECK(rig.commands->nextFileName() == "other.movs");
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
  REQUIRE(rig.commands->question() == Question::Replace);
  CHECK(rig.commands->next() == (before_new ? Next::StartNew : Next::Nothing));
  CHECK(mov::test::read_bytes(path) == "not ours");
  CHECK(rig.layers().count() == 1);

  SECTION("Replace") {
    rig.commands->replace();
    CHECK(rig.commands->question() == Question::NoQuestion);
    REQUIRE(rig.settle());
    CHECK(first_layer(path) == "since");
    CHECK(rig.layers().count() == (before_new ? 0 : 1));
  }
  SECTION("Cancel") {
    // Of the question that closed before this one opened.
    rig.commands->giveUp(Question::SaveFirst);
    CHECK(rig.commands->question() == Question::Replace);
    rig.commands->giveUp(Question::Replace);
    CHECK(rig.commands->question() == Question::NoQuestion);
    REQUIRE(rig.settle());
    CHECK(mov::test::read_bytes(path) == "not ours");
    CHECK(rig.layers().count() == 1);
    CHECK(rig.sessions->changed());
  }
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
  put(R"("version":"1.0")", R"("version":"1.1")");
  std::ofstream{path, std::ios::binary} << text;
  rig.commands->openFile(url_of(path));
  REQUIRE(rig.settle());
  REQUIRE(rig.sessions->has_file());
  CHECK(rig.commands->needsFile());
  CHECK(rig.commands->fileName() == "newer.movs");
  rig.commands->save();
  REQUIRE(rig.proposed.size() == 1);
  CHECK(path_of(rig.proposed[0]) == rig.files / "newer copy.movs");
}

TEST_CASE("a session is proposed where the last one was",
          "[app][session_commands]") {
  Rig rig;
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

TEST_CASE("the sessions opened and saved last are remembered",
          "[app][session_commands]") {
  Rig rig;
  int told = 0;
  QObject::connect(rig.recent, &app::RecentSessions::rowsChanged, rig.recent,
                   [&] { ++told; });
  const auto names = [&rig] {
    QStringList out;
    std::ranges::transform(rig.recent->rows(), std::back_inserter(out),
                           &app::RecentSession::name);
    return out;
  };
  CHECK(names().isEmpty());
  const auto other = rig.other_file();
  rig.changed_since();
  CHECK(told == 2);
  REQUIRE(names() == QStringList{"ivan.movs", "other.movs"});
  CHECK(rig.settings.current().remembered.recent_sessions ==
        std::vector{rig.files / "ivan.movs", other});
  CHECK(rig.recent->rows()[0].folder.endsWith(
      QString::fromStdU16String(rig.files.path().filename().u16string())));

  // One that does not open is not one of them.
  rig.commands->open(rig.files / "none.movs");
  rig.commands->discard();
  REQUIRE(rig.settle());
  CHECK(told == 2);

  rig.commands->openRecent(1);
  CHECK(rig.commands->nextFileName() == "other.movs");
  rig.commands->discard();
  REQUIRE(rig.settle());
  CHECK(rig.layers().count() == 2);
  CHECK(names() == QStringList{"other.movs", "ivan.movs"});
  // There is no such row.
  rig.commands->openRecent(2);
  rig.commands->openRecent(-1);
  CHECK(rig.asked().empty());
  CHECK_FALSE(rig.sessions->opening());

  // Another change of the settings is none of theirs.
  told = 0;
  rig.settings.update([](mov::view::UserSettings& settings) {
    settings.remembered.first_run_dismissed = true;
  });
  CHECK(told == 0);
  rig.recent->clear();
  CHECK(told == 1);
  CHECK(names().isEmpty());
  CHECK(rig.settings.current().remembered.recent_sessions.empty());
}

TEST_CASE("a session that Add data finds is asked about",
          "[app][session_commands]") {
  Rig rig;
  const auto other = rig.other_file();
  rig.add_layer();
  rig.state->addData()->addFiles({url_of(other)});
  REQUIRE(mov::test::drive_until(
      [&] { return rig.commands->question() != Question::NoQuestion; },
      std::chrono::seconds{30}));
  CHECK(rig.commands->next() == Next::Open);
  CHECK(rig.commands->nextFileName() == "other.movs");
  CHECK(rig.layers().count() == 1);
}

TEST_CASE("only a file of this computer is opened", "[app][session_commands]") {
  Rig rig;
  rig.commands->openFile(QUrl{QStringLiteral("https://example.com/a.movs")});
  CHECK_FALSE(rig.sessions->opening());
  CHECK(rig.told("The session could not be opened"));
}

TEST_CASE("the end of the login session asks nothing",
          "[app][session_commands]") {
  Rig rig;
  rig.add_layer();
  rig.guard->end_login();
  CHECK(rig.guard->requestQuit());
  CHECK(rig.guard->requestQuit());
  CHECK(rig.asked().empty());
  // Another application refused to go, and the user goes on here.
  rig.time.advance(app::QuitGuard::login_end_lasts);
  CHECK_FALSE(rig.guard->requestQuit());
  CHECK(rig.asked() == std::vector{Next::Quit});
}
