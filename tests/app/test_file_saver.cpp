// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// One file at a time from the save dialog to its toast, whatever it is of: a
// text, an image painted on the pool, one painted on the GUI thread. What a
// chart's data and images add to that is in test_export.cpp.

#include <QByteArray>
#include <QCoreApplication>
#include <QObject>
#include <QString>
#include <QThread>
#include <QThreadPool>
#include <QUrl>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <chrono>
#include <expected>
#include <new>
#include <optional>
#include <ostream>
#include <string>
#include <string_view>
#include <vector>

#include "export_test_support.hpp"
#include "mov/app/file_saver.hpp"
#include "mov/app/image_job.hpp"
#include "mov/app/netcdf_queue.hpp"
#include "mov/app/notification_list_model.hpp"
#include "mov/app/toast.hpp"
#include "mov/app/write_error.hpp"
#include "mov/core/stop_token.hpp"
#include "mov/io/error.hpp"
#include "mov/test/global_pool.hpp"
#include "mov/test/manual_time.hpp"
#include "mov/test/message_capture.hpp"
#include "mov/test/qt_drive.hpp"
#include "mov/test/scratch_dir.hpp"

namespace app = mov::app;
namespace core = mov::core;
namespace io = mov::io;
using app::FileSaver;
using app::FileToSave;
using app::NotificationListModel;
using app::Toast;
using mov::test::entry_names;
using mov::test::GlobalPool;
using mov::test::MessageCapture;
using mov::test::read_bytes;
using mov::test::ScratchDir;
using mov::test::write_bytes;
using mov::test::app::Meeting;
using mov::test::app::url_of;
using namespace std::chrono_literals;

namespace {

/// What is saved, and where it is made.
enum class Kind { text, pool_image, gui_image };

[[nodiscard]] FileToSave text_file(std::string_view text) {
  return {
      .file_name = "marks-Ivan.csv",
      .content = app::TextWriter{
          [text = std::string{text}](
              std::ostream& out,
              const core::StopToken& stop) -> std::expected<void, io::Error> {
            if (stop.stop_requested()) {
              return std::unexpected{io::Error{io::Cancelled{}}};
            }
            out << text;
            return {};
          }}};
}

/// An image of nothing in particular, painted on `thread`.
[[nodiscard]] FileToSave image_file(app::PaintThread thread) {
  return {
      .file_name = "scatter-Ivan.png",
      .content = app::ImageJob{
          .lay_out = [thread]()
              -> std::expected<app::ImageJob::Paint, app::ImageExportError> {
            return [thread](const core::StopToken& stop) -> app::ImageBytes {
              const bool on_gui = QThread::currentThread() ==
                                  QCoreApplication::instance()->thread();
              if (stop.stop_requested()) {
                return std::unexpected{app::export_cancelled()};
              }
              return on_gui == (thread == app::PaintThread::gui)
                         ? QByteArray{"an image"}
                         : QByteArray{"on the wrong thread"};
            };
          },
          .paint_on = thread}};
}

[[nodiscard]] FileToSave file_of(Kind kind) {
  switch (kind) {
    case Kind::text:
      return text_file("a,b\r\n1,2\r\n");
    case Kind::pool_image:
      return image_file(app::PaintThread::pool);
    case Kind::gui_image:
      break;
  }
  return image_file(app::PaintThread::gui);
}
[[nodiscard]] std::string_view bytes_of(Kind kind) {
  return kind == Kind::text ? "a,b\r\n1,2\r\n" : "an image";
}

struct Rig {
  explicit Rig(std::optional<int> meet_at = std::nullopt) : meeting{meet_at} {}
  Rig(const Rig&) = delete;
  Rig& operator=(const Rig&) = delete;
  Rig(Rig&&) = delete;
  Rig& operator=(Rig&&) = delete;
  /// The pool waits for its task, which may wait for the test.
  ~Rig() { meeting.go_on(); }

  /// Proposes a file and accepts the save dialog with `target`.
  void save(FileToSave file, const std::filesystem::path& target) {
    const QUrl proposed = saver.propose(std::move(file));
    REQUIRE(not proposed.isEmpty());
    saver.saveTo(url_of(target));
  }
  void finish() {
    REQUIRE(mov::test::drive_until([this] { return not saver.busy(); }, 60s));
  }
  [[nodiscard]] QString text(int role) const {
    REQUIRE(toasts.rowCount({}) == 1);
    return toasts.data(toasts.index(0), role).toString();
  }
  [[nodiscard]] Toast::Kind kind() const {
    REQUIRE(toasts.rowCount({}) == 1);
    return toasts.data(toasts.index(0), NotificationListModel::KindRole)
        .value<Toast::Kind>();
  }

  mov::test::ManualTime time{core::Time{}};
  NotificationListModel toasts{time};
  Meeting meeting;
  app::NetcdfQueue queue;
  QThreadPool image_pool;
  FileSaver saver{app::FileSaverServices{.netcdf = queue,
                                         .image_pool = image_pool,
                                         .toasts = toasts,
                                         .clock = time,
                                         .timers = time,
                                         .watch_stop = meeting.watch()}};
};

}  // namespace

TEST_CASE("a file is saved under the name that its dialog gave",
          "[app][file_saver]") {
  const ScratchDir dir;
  Rig rig{0};  // held until it has been looked at
  const Kind kind = GENERATE(Kind::text, Kind::pool_image, Kind::gui_image);
  const QUrl proposed = rig.saver.propose(file_of(kind));
  CHECK(proposed.fileName() == (kind == Kind::text
                                    ? QStringLiteral("marks-Ivan.csv")
                                    : QStringLiteral("scatter-Ivan.png")));
  rig.saver.saveTo(url_of(dir / "saved"));
  CHECK(rig.saver.busy());
  rig.meeting.go_on();
  rig.finish();
  CHECK(read_bytes(dir / "saved") == bytes_of(kind));
  CHECK(rig.kind() == Toast::Kind::success);
  CHECK(rig.text(NotificationListModel::BodyRole)
            .contains(QStringLiteral("saved")));
  // The next one is proposed beside it, whatever it is of.
  CHECK(rig.saver.propose(file_of(Kind::text)) ==
        url_of(dir / "marks-Ivan.csv"));
}

TEST_CASE("what an open save dialog names is what is saved",
          "[app][file_saver]") {
  const ScratchDir dir;
  Rig rig;
  const Kind first = GENERATE(Kind::text, Kind::pool_image);
  const Kind other = GENERATE(Kind::text, Kind::gui_image);
  std::vector<bool> told;
  QObject::connect(&rig.saver, &FileSaver::pendingChanged,
                   [&] { told.push_back(rig.saver.pending()); });
  CHECK(rig.saver.idle());
  REQUIRE(not rig.saver.propose(file_of(first)).isEmpty());
  CHECK(rig.saver.pending());
  CHECK(not rig.saver.idle());
  // Another is refused while the dialog is open.
  CHECK(rig.saver.propose(file_of(other)).isEmpty());
  CHECK(told == std::vector{true});
  rig.saver.saveTo(url_of(dir / "saved"));
  CHECK(not rig.saver.pending());
  CHECK(told == std::vector{true, false});
  rig.finish();
  CHECK(read_bytes(dir / "saved") == bytes_of(first));
  // And taken once it is not.
  CHECK(not rig.saver.propose(file_of(other)).isEmpty());
  rig.saver.dropProposal();
  CHECK(rig.saver.idle());
  CHECK(not rig.saver.propose(file_of(other)).isEmpty());
  // A place that is no file ends the proposal too.
  rig.saver.saveTo(QUrl{QStringLiteral("https://example.org/a.csv")});
  CHECK(rig.saver.idle());
  CHECK(told == std::vector{true, false, true, false, true, false});
}

TEST_CASE("one save at a time", "[app][file_saver]") {
  const ScratchDir dir;
  GlobalPool pool{1};
  Rig rig;
  pool.hold(1);
  rig.save(file_of(Kind::text), dir / "a.csv");
  const Kind kind = GENERATE(Kind::text, Kind::pool_image, Kind::gui_image);
  CHECK(rig.saver.propose(file_of(kind)).isEmpty());
  // So there is nothing to save, which only a fault of the caller's asks for.
  {
    const MessageCapture messages;
    rig.saver.saveTo(url_of(dir / "b.csv"));
    CHECK(messages.any_contains("without a proposal"));
  }
  pool.release();
  rig.finish();
  CHECK(entry_names(dir.path()) == std::vector<std::string>{"a.csv"});
}

TEST_CASE("cancel at every poll of a save", "[app][file_saver]") {
  const Kind kind = GENERATE(Kind::text, Kind::pool_image, Kind::gui_image);
  const int polls = [&] {
    const ScratchDir dir;
    Rig rig;
    rig.save(file_of(kind), dir / "target");
    rig.finish();
    REQUIRE(rig.kind() == Toast::Kind::success);
    return rig.meeting.polls();
  }();
  // A text: before it is written, in its writer and around the fsync. An image:
  // before and after the layout too.
  REQUIRE(polls >= 4);
  for (int at = 0; at < polls; ++at) {
    CAPTURE(kind, polls, at);
    const ScratchDir dir;
    write_bytes(dir / "target", "old");
    Rig rig{at};
    rig.save(file_of(kind), dir / "target");
    REQUIRE(mov::test::drive_until([&] { return rig.meeting.arrived(); }, 30s));
    rig.saver.cancel();
    rig.meeting.go_on();
    rig.finish();
    CHECK(rig.text(NotificationListModel::TitleRole) ==
          QStringLiteral("Export cancelled"));
    CHECK(entry_names(dir.path()) == std::vector<std::string>{"target"});
    CHECK(read_bytes(dir / "target") == "old");
  }
}

TEST_CASE("a file that cannot be made says why", "[app][file_saver]") {
  const ScratchDir dir;
  write_bytes(dir / "target", "old");
  Rig rig;
  const bool is_text = GENERATE(true, false);
  rig.save(
      is_text ? FileToSave{.file_name = "marks.csv",
                           .content =
                               app::TextWriter{
                                   [](std::ostream& out, const core::StopToken&)
                                       -> std::expected<void, io::Error> {
                                     out << "a,b";
                                     throw std::bad_alloc{};
                                   }}}
              : FileToSave{.file_name = "scatter.png",
                           .content =
                               app::ImageJob{
                                   .lay_out =
                                       [] {
                                         return std::unexpected{
                                             app::ImageExportError::no_room};
                                       },
                                   .paint_on = app::PaintThread::pool}},
      dir / "target");
  rig.finish();
  CHECK(rig.kind() == Toast::Kind::error);
  CHECK(rig.text(NotificationListModel::BodyRole)
            .contains(is_text ? QStringLiteral("memory")
                              : QStringLiteral("no room")));
  CHECK(entry_names(dir.path()) == std::vector<std::string>{"target"});
  CHECK(read_bytes(dir / "target") == "old");
}
