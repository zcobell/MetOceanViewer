// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QObject>
#include <QString>
#include <QStringList>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <variant>
#include <vector>

#include "mov/app/clock.hpp"
#include "mov/app/once_per_turn.hpp"
#include "mov/app/read_error.hpp"
#include "mov/app/session_capture.hpp"
#include "mov/app/session_install.hpp"
#include "mov/app/session_parts.hpp"
#include "mov/app/timer.hpp"
#include "mov/app/toast.hpp"
#include "mov/app/write_error.hpp"
#include "mov/core/stop_token.hpp"
#include "mov/core/time.hpp"
#include "mov/io/file_written.hpp"
#include "mov/io/session.hpp"
#include "mov/view/layer_id.hpp"
#include "mov/view/session.hpp"
#include "mov/view/type_states.hpp"

namespace mov::app {

class DisplaySetting;
class NotificationListModel;
class SettingsStore;

/// What Sessions works with; each must outlive it.
struct SessionsServices {
  SessionParts parts;
  NotificationListModel& toasts;
  /// Where the map was and which station types were shown, as the user has
  /// them outside of any session.
  const SettingsStore& settings;
  const DisplaySetting& display;
  const Clock& clock;
  TimerSource& timers;
  /// For tests: called on the pool with the name of each step of an open and a
  /// save. What it throws is what the step throws.
  std::function<void(const char*)> on_step = {};
  /// What the layers of a session may take; less in tests.
  std::uint64_t largest = io::session_limits::memory_bytes;
};

/// The session has no file.
struct Untitled {
  friend bool operator==(const Untitled&, const Untitled&) = default;
};
/// It is what is in the file, with the changes since.
struct SavedIn {
  std::filesystem::path path;
  friend bool operator==(const SavedIn&, const SavedIn&) = default;
};
/// The file has more than this version could read, which a save over it would
/// lose: save() does not write it.
struct OpenedInPart {
  std::filesystem::path path;
  /// What it has, a line each (session_words::lost).
  QString lost;
  friend bool operator==(const OpenedInPart&, const OpenedInPart&) = default;
};
using SessionFileState = std::variant<Untitled, SavedIn, OpenedInPart>;

/// The session: all that is on screen, as one that can be saved to a file and
/// opened again.
///
/// What a session holds is view::SessionWork, what the user made, and
/// view::SessionLook, where the user was looking. Only another work is a
/// change.
///
/// - **save** takes the session as it is at the call, which takes no time, and
///   writes it on the pool. What the user does meanwhile is a change since.
/// - **open** reads the file on the pool and builds its layers there. Until all
///   of it is ready nothing changes, and an error or a Cancel leaves the
///   session as it was. Then it takes the place of the session in one turn
///   (install_session).
/// - **Changes that are not saved** are never dropped without a question, nor
///   files that are still being added. open() asks in a toast, and again if
///   there is more to lose since the user agreed. start_new() does not ask:
///   whoever calls it has.
/// - **One at a time.** While a session is saved none is opened or started, and
///   while one is opened none is saved; a toast says so. Another open() ends
///   the one before, and reads its file once that one's read has ended: two
///   large sessions are never in memory beside the open one.
/// - **No save is refused for a network's answer**: one that has no room is
///   left out, and the toast names its station. A layer that no session can
///   hold, and layers that are too many for one, are told of when they are
///   added.
/// - **While a session has a file, the map's place and the station types shown
///   are the session's**, and the user's settings keep theirs. start_new()
///   brings these back.
/// - **A file that another program wrote** since it was read or saved is not
///   replaced by save() before the user has said so in a toast.
/// - The destructor stops what runs, and waits for nothing: the tasks hold
///   values and a flag, never this object. A file being saved then stays as it
///   was before.
///
/// GUI thread.
class Sessions : public ToastSource {
  Q_OBJECT

 public:
  /// Of the layers of a file, before it is known how many there are.
  using LayerIds = std::array<view::LayerId, io::session_limits::layers>;

  /// How long one runs before its toast shows.
  static constexpr std::chrono::milliseconds progress_delay{1000};
  /// An answer sooner after a question than this is no answer, but the second
  /// click of a double click on what was there before.
  static constexpr std::chrono::milliseconds least_reading_time{500};
  static constexpr ActionId cancel_action{1};
  static constexpr ActionId open_action{2};
  static constexpr ActionId replace_action{3};

  /// What became of a call of save().
  enum class SaveStart : std::uint8_t {
    started,
    /// Nothing is written: the session has no file, or one that has more
    /// (OpenedInPart). save_as() with a path from the user.
    needs_path,
    /// Another one runs.
    refused,
  };
  enum class End : std::uint8_t { done, failed };

  explicit Sessions(const SessionsServices& services,
                    QObject* parent = nullptr);
  Sessions(const Sessions&) = delete;
  Sessions& operator=(const Sessions&) = delete;
  Sessions(Sessions&&) = delete;
  Sessions& operator=(Sessions&&) = delete;
  ~Sessions() override;

  [[nodiscard]] const SessionFileState& file() const noexcept { return file_; }
  /// The session has a file.
  [[nodiscard]] bool has_file() const noexcept {
    return not std::holds_alternative<Untitled>(file_);
  }
  /// The user would lose something without a save: the work is not the file's,
  /// or, without a file, is_worth_keeping.
  [[nodiscard]] bool changed() const;
  [[nodiscard]] bool opening() const noexcept;
  [[nodiscard]] bool saving() const noexcept;

  void open(std::filesystem::path path);
  [[nodiscard]] SaveStart save();
  /// Writes the session to `path`, which is its file from then on. Whoever
  /// asked for the path has asked whether a file there may be replaced.
  [[nodiscard]] SaveStart save_as(std::filesystem::path path);
  /// An empty session, without a question. Whether it was started.
  [[nodiscard]] bool start_new();
  /// Stops what runs.
  void cancel();

  void act(ActionId id, RequestGeneration generation) override;

 Q_SIGNALS:
  /// file() is another.
  void fileChanged();
  /// changed() is other than it was told last; at most once a turn.
  void changedChanged();
  /// opening() or saving() changed. What was opened or saved is in place, and a
  /// slot may start the next.
  void busyChanged();
  /// A save has ended, for whoever waits for it to go on.
  void saveEnded(mov::app::Sessions::End end);

 private:
  using StopFlag = std::shared_ptr<std::atomic<bool>>;
  /// How a file was when this session last knew it.
  struct FileStamp {
    std::uintmax_t size;
    std::filesystem::file_time_type written;
    friend bool operator==(const FileStamp&, const FileStamp&) = default;
  };
  [[nodiscard]] static std::optional<FileStamp> stamp_of(
      const std::filesystem::path& path) noexcept;

  // ---- What the tasks bring ----
  struct Opened {
    /// Never null. By a pointer, since the result of a task must move without a
    /// throw, and a std::map of Microsoft's library may not.
    std::unique_ptr<PreparedSession> session;
    /// From before it was read, so that a change meanwhile is seen.
    std::optional<FileStamp> stamp;
    /// Empty for a file that was read whole.
    QString lost;
  };
  struct Saved {
    io::FileWritten file;
    std::optional<FileStamp> stamp;
    /// The names of the stations whose answers had no room.
    QStringList left_out;
  };
  struct ChangedOnDisk {};
  using SaveResult =
      std::expected<std::variant<Saved, ChangedOnDisk>, WriteError>;

  /// What another session would take the place of.
  struct Losses {
    WorkNow work;
    /// The work is not saved.
    bool changed;
    /// AddData::unfinished.
    std::vector<std::uint64_t> files;
  };
  enum class Kind : std::uint8_t { opening, saving };
  /// What runs. The generation is its name, and that of its toasts.
  struct Running {
    std::uint64_t generation;
    Kind kind;
    std::filesystem::path path;
    StopFlag stop;
  };
  struct Busy {
    bool opening = false;
    bool saving = false;
    friend bool operator==(const Busy&, const Busy&) = default;
  };
  /// A question that a toast asks.
  struct Question {
    std::filesystem::path path;
    core::Time asked;
    /// Of an open; nullopt for a save over a file that another program changed.
    std::optional<Losses> loses;
  };

  /// What would be lost now; nullopt for nothing.
  [[nodiscard]] std::optional<Losses> at_stake() const;
  /// Whether who agreed to lose `agreed` has agreed to lose `now`.
  [[nodiscard]] static bool covers(const Losses& agreed, const Losses& now);
  [[nodiscard]] WorkNow work() const;
  /// Follows whatever a session holds.
  void follow_parts();
  /// Opens `path`; the user has agreed to lose `agreed`.
  void read(std::filesystem::path path, std::optional<Losses> agreed);
  /// Has the pool read the file of the open that runs.
  void post_read(const Running& run, std::optional<Losses> agreed);
  [[nodiscard]] static QueuedRead<Opened> read_file(
      const std::filesystem::path& path, const LayerIds& ids,
      const core::StopToken& stop,
      const std::function<void(const char*)>& on_step);
  void on_read(std::uint64_t generation, const std::optional<Losses>& agreed,
               QueuedRead<Opened> read);
  /// Puts what was read of `path` in place of the session, or tells why not.
  void end_open(std::filesystem::path path, const std::optional<Losses>& agreed,
                QueuedRead<Opened> read);
  /// Writes to `path`, but not over a file that is other than `expected`.
  void write(std::filesystem::path path, std::optional<FileStamp> expected);
  void on_written(std::uint64_t generation, WorkNow written,
                  const SaveResult& result);
  [[nodiscard]] End end_save(std::filesystem::path path, WorkNow written,
                             const SaveResult& result);

  // None of these tells: whoever calls them does, once all is in place.
  /// Starts a run, in place of what there was.
  const Running& start(Kind kind, std::filesystem::path path);
  /// Ends what an open does or a question asks: its result is dropped, and no
  /// toast of it can act any more.
  void abandon();
  /// What runs, when it is the run of `generation`; else null.
  [[nodiscard]] const Running* run_of(std::uint64_t generation) const noexcept;
  /// The run of `generation` has ended, unless another took its place.
  void finish(std::uint64_t generation);
  /// Emits busyChanged() if it is due: the last thing that a call does.
  void tell_busy();

  void ask(std::filesystem::path path, std::optional<Losses> loses);
  void show_question(const Question& question);
  /// The session is `file`'s from now on; whether that is another one, which
  /// the caller tells once the rest is in place.
  [[nodiscard]] bool set_file(SessionFileState file,
                              std::optional<FileStamp> stamp,
                              view::TypeStates types);
  /// Puts `session` in place of this one, as `file`'s. What can fail has been
  /// done (install_session).
  void install(PreparedSession session, SessionFileState file,
               std::optional<FileStamp> stamp) noexcept;
  /// Gives Details' chart window_, once it has data to show.
  void show_window();
  /// Tells changedChanged() when it is due.
  void check();
  /// Finds out what each new layer takes in a file.
  void weigh();
  void on_weighed(const std::vector<LayerShare>& shares);
  /// Tells, once, when the layers have become too many for one.
  void check_size();
  void show_progress();
  /// Shows a toast of the current generation, in place of the one there.
  void show(Toast::Kind kind, Message message,
            std::vector<ToastAction> actions = {}, bool stays = false);

  SessionsServices services_;
  SessionFileState file_;
  std::optional<FileStamp> stamp_;
  /// The station types as the file had them, with those that this version does
  /// not know; without a file, the settings'.
  view::TypeStates types_;
  /// The work in the file.
  WorkNow saved_;
  /// Of the session that was opened, until its station's data are on the chart
  /// or the user selects something else.
  std::optional<core::TimeRange> window_;
  bool told_changed_ = false;
  std::optional<Running> running_;
  Busy told_busy_;
  /// A task reads a file, perhaps of an open that was given up.
  bool reading_ = false;
  /// Posts the read of the open that runs, which waits for that task; else
  /// empty.
  std::function<void()> next_read_;
  std::optional<Question> question_;
  /// Of the last run or question.
  std::uint64_t generation_ = 0;
  std::unique_ptr<Timer> progress_timer_;
  OncePerTurn check_{*this, [this] { check(); }};
  /// What each layer takes in a file; nullopt while that is found out, and for
  /// one that no session can hold.
  std::map<view::LayerId, std::optional<io::SessionShare>> shares_;
  bool told_too_large_ = false;
};

}  // namespace mov::app
