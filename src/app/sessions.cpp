// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/sessions.hpp"

#include <QFuture>
#include <QObject>
#include <QString>
#include <QThreadPool>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <functional>
#include <iterator>
#include <memory>
#include <numeric>
#include <optional>
#include <string>
#include <system_error>
#include <utility>
#include <variant>
#include <vector>

#include "mov/app/chart.hpp"
#include "mov/app/compare.hpp"
#include "mov/app/compare_data.hpp"
#include "mov/app/compare_panel.hpp"
#include "mov/app/compare_set.hpp"
#include "mov/app/details.hpp"
#include "mov/app/display_setting.hpp"
#include "mov/app/display_task.hpp"
#include "mov/app/map_camera.hpp"
#include "mov/app/message.hpp"
#include "mov/app/notification_list_model.hpp"
#include "mov/app/project_layer.hpp"
#include "mov/app/project_layer_list_model.hpp"
#include "mov/app/read_error.hpp"
#include "mov/app/run_pairs.hpp"
#include "mov/app/selection.hpp"
#include "mov/app/session_capture.hpp"
#include "mov/app/session_install.hpp"
#include "mov/app/session_words.hpp"
#include "mov/app/settings_store.hpp"
#include "mov/app/station_layers.hpp"
#include "mov/app/task_watch.hpp"
#include "mov/app/toast.hpp"
#include "mov/app/write_error.hpp"
#include "mov/core/overloaded.hpp"
#include "mov/core/station.hpp"
#include "mov/core/stop_token.hpp"
#include "mov/core/version.hpp"
#include "mov/fetch/thrown.hpp"
#include "mov/io/error.hpp"
#include "mov/io/file_written.hpp"
#include "mov/io/read.hpp"
#include "mov/io/read_limits.hpp"
#include "mov/io/session.hpp"
#include "mov/io/text_file.hpp"
#include "mov/providers/guarded.hpp"
#include "mov/providers/take_finished.hpp"
#include "mov/view/display.hpp"
#include "mov/view/session.hpp"

namespace mov::app {

namespace {

[[nodiscard]] core::StationText plain_text(std::string text) {
  return core::StationText::make(std::move(text)).value_or(core::StationText{});
}

[[nodiscard]] view::SessionImprint imprint_of(const DisplaySetting& display,
                                              core::Time now) {
  const view::DisplayChoice& choice = display.choice();
  return {.application = plain_text(core::to_string(core::running_version())),
          .saved = std::chrono::floor<std::chrono::seconds>(now),
          .display = {.units = choice.units,
                      .zone = plain_text(std::visit(
                          core::Overloaded{[](view::SystemZone) {
                                             return std::string{
                                                 view::system_zone_token};
                                           },
                                           [](const view::ZoneId& zone) {
                                             return std::string{zone.view()};
                                           }},
                          choice.zone))}};
}

[[nodiscard]] core::StopToken token_of(
    const std::shared_ptr<std::atomic<bool>>& stop) {
  return core::StopToken{[stop] { return stop->load(); }};
}

[[nodiscard]] Toast untied(Toast::Kind kind, Message message) {
  return {.kind = kind, .message = std::move(message), .origin = std::nullopt};
}

}  // namespace

Sessions::Sessions(const SessionsServices& services, QObject* parent)
    : ToastSource{parent},
      services_{services},
      types_{services.settings.current().remembered.network_types},
      saved_{work()},
      progress_timer_{services.timers.make_timer([this] { show_progress(); })} {
  if (not services_.on_step) {
    services_.on_step = [](const char*) {};
  }
  follow_parts();
}

Sessions::~Sessions() {
  if (running_) {
    running_->stop->store(true);
  }
}

void Sessions::follow_parts() {
  const SessionParts& parts = services_.parts;
  const auto ask_check = [this] { check_.ask(); };
  const ProjectLayerListModel* const layers = &parts.layers;
  QObject::connect(layers, &ProjectLayerListModel::layersChanged, this,
                   ask_check);
  QObject::connect(layers, &ProjectLayerListModel::lineStyleChanged, this,
                   ask_check);
  QObject::connect(layers, &ProjectLayerListModel::plotSettingsChanged, this,
                   ask_check);
  QObject::connect(layers, &ProjectLayerListModel::settingsChanged, this,
                   ask_check);
  QObject::connect(layers, &ProjectLayerListModel::countChanged, this,
                   &Sessions::weigh);
  QObject::connect(&parts.networks, &StationLayers::shownChanged, this,
                   ask_check);
  QObject::connect(&parts.pairs, &RunPairs::changed, this, ask_check);
  const CompareSet* const compared = &parts.compare.set();
  QObject::connect(compared, &CompareSet::added, this, ask_check);
  QObject::connect(compared, &CompareSet::removed, this, ask_check);
  QObject::connect(compared, &CompareSet::shownChanged, this, ask_check);
  QObject::connect(&parts.compare.data(), &CompareData::rangeChanged, this,
                   ask_check);
  QObject::connect(&parts.compare.panel(), &ComparePanel::measureChanged, this,
                   ask_check);
  QObject::connect(parts.details.chart(), &Chart::contentChanged, this,
                   &Sessions::show_window);
  QObject::connect(&parts.selection, &Selection::changed, this,
                   [this] { window_.reset(); });
}

// ---- What there is ----

WorkNow Sessions::work() const { return work_now(services_.parts, types_); }

bool Sessions::changed() const {
  const WorkNow now = work();
  return has_file() ? not is_same_work(saved_, now)
                    : view::is_worth_keeping(now.work);
}

bool Sessions::opening() const noexcept {
  return running_ and std::holds_alternative<Opening>(running_->what);
}

bool Sessions::saving() const noexcept {
  return running_ and std::holds_alternative<Saving>(running_->what);
}

void Sessions::check() {
  const bool now = changed();
  if (std::exchange(told_changed_, now) != now) {
    Q_EMIT changedChanged();
  }
}

void Sessions::set_file(SessionFileState file, std::optional<FileStamp> stamp,
                        view::TypeStates types) {
  stamp_ = stamp;
  types_ = std::move(types);
  const bool other = file_ != file;
  file_ = std::move(file);
  services_.parts.camera.set_remembering(not has_file());
  if (other) {
    Q_EMIT fileChanged();
  }
}

std::optional<Sessions::FileStamp> Sessions::stamp_of(
    const std::filesystem::path& path) noexcept {
  std::error_code failed;
  const std::uintmax_t size = std::filesystem::file_size(path, failed);
  if (failed) {
    return std::nullopt;
  }
  const auto written = std::filesystem::last_write_time(path, failed);
  return failed ? std::nullopt
                : std::optional{FileStamp{.size = size, .written = written}};
}

// ---- What runs ----

std::uint64_t Sessions::start(std::filesystem::path path,
                              std::variant<Opening, Saving> what,
                              StopFlag stop) {
  abandon();
  running_.emplace(Running{.path = std::move(path),
                           .what = std::move(what),
                           .stop = std::move(stop)});
  progress_timer_->start(progress_delay);
  Q_EMIT busyChanged();
  return generation_;
}

void Sessions::abandon() {
  withdraw(RequestGeneration{generation_});
  ++generation_;
  question_.reset();
  progress_timer_->stop();
  if (running_) {
    running_->stop->store(true);
    running_.reset();
    Q_EMIT busyChanged();
  }
}

std::optional<Sessions::Running> Sessions::take(std::uint64_t generation) {
  if (generation != generation_ or not running_) {
    return std::nullopt;
  }
  progress_timer_->stop();
  return std::exchange(running_, std::nullopt);
}

void Sessions::cancel() {
  if (opening()) {
    abandon();
  } else if (running_) {
    // It may be past its last look at the flag: its end tells.
    running_->stop->store(true);
  }
}

// ---- Open ----

void Sessions::open(std::filesystem::path path) {
  if (saving()) {
    services_.toasts.post(
        untied(Toast::Kind::info, session_words::wait_for_save()));
    return;
  }
  WorkNow now = work();
  if (changed()) {
    ask(std::move(path), std::move(now));
  } else {
    read(std::move(path), std::move(now));
  }
}

void Sessions::read(std::filesystem::path path, WorkNow agreed) {
  auto stop = std::make_shared<std::atomic<bool>>(false);
  const std::uint64_t generation =
      start(path, Opening{.agreed = std::move(agreed)}, stop);
  // Nothing may follow: the pool can be done already, and all of it runs here.
  providers::run_guarded(
      *QThreadPool::globalInstance(),
      [path = std::move(path), stop = token_of(stop),
       // Before it is known how many there are.
       ids = services_.parts.layers.reserve_ids(io::session_limits::layers),
       on_step = services_.on_step] {
        return read_file(path, ids, stop, on_step);
      },
      [](fetch::Thrown thrown) noexcept -> QueuedRead<Opened> {
        return std::unexpected{ReadError{thrown}};
      })
      .then(this, [this, generation](QFuture<QueuedRead<Opened>> read) {
        on_read(generation, providers::take_finished(read));
      });
}

QueuedRead<Sessions::Opened> Sessions::read_file(
    const std::filesystem::path& path, const std::vector<view::LayerId>& ids,
    const core::StopToken& stop,
    const std::function<void(const char*)>& on_step) {
  const std::optional<FileStamp> stamp = stamp_of(path);
  on_step("read");
  auto file = io::read_session(path, {.limits = {}, .stop = stop});
  if (not file) {
    return std::unexpected{ReadError{std::move(file).error()}};
  }
  on_step("convert");
  io::Read<view::SessionState> state = std::move(*file).and_then(
      [&ids](const io::SessionFile& of) { return view::from_file(of, ids); });
  on_step("build");
  auto session = prepare_session(std::move(state.value), stop);
  if (not session) {
    return std::unexpected{ReadError{io::Error{session.error()}}};
  }
  on_step("tell");
  QString lost = session_words::lost(state.warnings);
  auto prepared = std::make_unique<PreparedSession>(*std::move(session));
  return Opened{
      .session = std::move(prepared), .stamp = stamp, .lost = std::move(lost)};
}

void Sessions::on_read(std::uint64_t generation, QueuedRead<Opened> read) {
  std::optional<Running> run = take(generation);
  if (not run) {
    drop_on_pool(std::move(read));
    return;
  }
  end_open(*std::move(run), std::move(read));
  Q_EMIT busyChanged();
}

void Sessions::end_open(Running run, QueuedRead<Opened> read) {
  if (not read) {
    show(Toast::Kind::error, session_words::not_opened(run.path, read.error()));
    return;
  }
  WorkNow now = work();
  if (changed() and not is_same_work(std::get<Opening>(run.what).agreed, now)) {
    drop_on_pool(std::move(read));
    ask(std::move(run.path), std::move(now));
    return;
  }
  const bool whole = read->lost.isEmpty();
  set_file(whole ? SessionFileState{SavedIn{.path = run.path}}
                 : SessionFileState{OpenedInPart{.path = run.path,
                                                 .lost = read->lost}},
           read->stamp, read->session->work.types);
  install(std::move(*read->session));
  if (whole) {
    show(Toast::Kind::info, session_words::opened(run.path));
  } else {
    show(Toast::Kind::warning,
         session_words::opened_in_part(run.path, read->lost));
  }
}

void Sessions::install(PreparedSession session) {
  const std::optional<core::TimeRange> window = session.look.window;
  install_session(services_.parts, std::move(session));
  window_ = window;
  show_window();
  // Not the file's: what the application makes of it at once is no change.
  saved_ = work();
  check();
}

void Sessions::show_window() {
  Chart& chart = *services_.parts.details.chart();
  if (window_ and chart.viewport()) {
    const core::TimeRange window = *window_;
    window_.reset();
    chart.set_window(window);
  }
}

bool Sessions::start_new() {
  if (saving()) {
    services_.toasts.post(
        untied(Toast::Kind::info, session_words::wait_for_save()));
    return false;
  }
  abandon();
  PreparedSession next;
  if (has_file()) {
    const auto& user = services_.settings.current().remembered;
    next.look.camera = user.camera;
    next.work.types = user.network_types;
  } else {
    next.look.camera = services_.parts.camera.position();
    next.work.types = work().work.types;
  }
  set_file(Untitled{}, std::nullopt, next.work.types);
  install(std::move(next));
  return true;
}

// ---- Save ----

Sessions::SaveStart Sessions::save() {
  const auto* const saved = std::get_if<SavedIn>(&file_);
  if (saved == nullptr) {
    return SaveStart::needs_path;
  }
  if (running_) {
    services_.toasts.post(
        untied(Toast::Kind::info, saving() ? session_words::wait_for_save()
                                           : session_words::wait_for_open()));
    return SaveStart::refused;
  }
  write(saved->path, stamp_);
  return SaveStart::started;
}

Sessions::SaveStart Sessions::save_as(std::filesystem::path path) {
  if (running_) {
    services_.toasts.post(
        untied(Toast::Kind::info, saving() ? session_words::wait_for_save()
                                           : session_words::wait_for_open()));
    return SaveStart::refused;
  }
  write(std::move(path), std::nullopt);
  return SaveStart::started;
}

void Sessions::write(std::filesystem::path path,
                     std::optional<FileStamp> expected) {
  const WorkNow now = work();
  CapturedSession captured = capture_session(services_.parts, now.work);
  if (window_) {
    captured.state.look.window = window_;  // the chart does not have it yet
  }
  const view::SessionImprint imprint =
      imprint_of(services_.display, services_.clock.now());
  auto stop = std::make_shared<std::atomic<bool>>(false);
  const std::uint64_t generation = start(path, Saving{.work = now}, stop);
  // Nothing may follow, as in read().
  providers::run_guarded(
      *QThreadPool::globalInstance(),
      [path = std::move(path), expected, captured = std::move(captured),
       imprint, stop = token_of(stop),
       on_step = services_.on_step]() mutable -> SaveResult {
        const std::optional<FileStamp> there = stamp_of(path);
        if (expected and there and there != expected) {
          return ChangedOnDisk{};
        }
        on_step("convert");
        const io::SessionFile file =
            view::to_file(completed(std::move(captured)), imprint);
        io::remove_abandoned_writes(path);
        on_step("write");
        return io::file_written(io::write_session(path, file, stop))
            .transform([&path](io::FileWritten written) {
              return std::variant<Saved, ChangedOnDisk>{
                  Saved{.file = std::move(written), .stamp = stamp_of(path)}};
            })
            .transform_error(
                [](io::Error error) { return WriteError{std::move(error)}; });
      },
      [](fetch::Thrown thrown) noexcept -> SaveResult {
        return std::unexpected{WriteError{thrown}};
      })
      .then(this, [this, generation](QFuture<SaveResult> written) {
        on_written(generation, providers::take_finished(written));
      });
}

void Sessions::on_written(std::uint64_t generation, const SaveResult& result) {
  std::optional<Running> run = take(generation);
  if (not run) {
    return;
  }
  const End end = end_save(*std::move(run), result);
  Q_EMIT busyChanged();
  Q_EMIT saveEnded(end);
}

Sessions::End Sessions::end_save(Running run, const SaveResult& result) {
  if (not result) {
    show(is_stopped(result.error()) ? Toast::Kind::info : Toast::Kind::error,
         session_words::not_saved(run.path, result.error()));
    return End::failed;
  }
  const auto* const saved = std::get_if<Saved>(&*result);
  if (saved == nullptr) {
    ask(std::move(run.path), std::nullopt);
    return End::failed;
  }
  saved_ = std::get<Saving>(std::move(run.what)).work;
  set_file(SavedIn{.path = run.path}, saved->stamp, saved_.work.types);
  const bool durable = not saved->file.not_durable.has_value();
  show(durable ? Toast::Kind::success : Toast::Kind::warning,
       session_words::saved(run.path,
                            saved->stamp.transform([](const FileStamp& s) {
                              return std::uint64_t{s.size};
                            }),
                            durable));
  check();
  return End::done;
}

// ---- Its toasts ----

void Sessions::show(Toast::Kind kind, Message message,
                    std::vector<ToastAction> actions, bool stays) {
  Toast toast{
      .kind = kind,
      .message = std::move(message),
      .origin = ToastOrigin{.source = this,
                            .generation = RequestGeneration{generation_},
                            .actions = std::move(actions)},
      .work = stays ? std::optional{ToastWork{}} : std::nullopt};
  // Not there when none was shown, or when the user closed it.
  if (not services_.toasts.update(toast)) {
    services_.toasts.post(std::move(toast));
  }
}

void Sessions::show_progress() {
  if (running_) {
    show(Toast::Kind::info,
         saving() ? session_words::saving(running_->path)
                  : session_words::opening(running_->path),
         {{.label = QStringLiteral("Cancel"), .id = cancel_action}}, true);
  }
}

void Sessions::ask(std::filesystem::path path, std::optional<WorkNow> loses) {
  abandon();
  show_question(question_.emplace(Question{.path = std::move(path),
                                           .generation = generation_,
                                           .asked = services_.clock.now(),
                                           .loses = std::move(loses)}));
}

void Sessions::show_question(const Question& question) {
  const bool opens = question.loses.has_value();
  show(Toast::Kind::warning,
       opens ? session_words::ask_open(question.path)
             : session_words::ask_replace(question.path),
       {opens ? ToastAction{.label = QStringLiteral("Open"), .id = open_action}
              : ToastAction{.label = QStringLiteral("Replace"),
                            .id = replace_action}},
       true);
}

void Sessions::act(ActionId id, RequestGeneration generation) {
  if (generation.value != generation_) {
    return;
  }
  if (id == cancel_action) {
    cancel();
    return;
  }
  if (not question_) {
    return;
  }
  Question& question = *question_;
  if (id != (question.loses ? open_action : replace_action)) {
    return;
  }
  const core::Time now = services_.clock.now();
  if (now - std::exchange(question.asked, now) < least_reading_time) {
    show_question(question);
    return;
  }
  Question answered = std::move(question);
  question_.reset();
  if (not answered.loses) {
    write(std::move(answered.path), std::nullopt);
    return;
  }
  const WorkNow work_then = *std::move(answered.loses);
  WorkNow current = work();
  if (is_same_work(work_then, current)) {
    read(std::move(answered.path), std::move(current));
  } else {
    ask(std::move(answered.path), std::move(current));
  }
}

// ---- The size ----

void Sessions::weigh() {
  const ProjectLayerListModel& layers = services_.parts.layers;
  std::erase_if(loads_, [&layers](const auto& load) {
    return layers.find(load.first) == nullptr;
  });
  std::vector<ProjectLayer> fresh;
  std::ranges::copy_if(layers.layers(), std::back_inserter(fresh),
                       [this](const ProjectLayer& layer) {
                         return not loads_.contains(layer.id);
                       });
  // A loop: each has a task of its own, whose result comes on its own.
  for (ProjectLayer& layer : fresh) {
    const view::LayerId id = layer.id;
    loads_.emplace(id, std::nullopt);
    providers::run_guarded(
        *QThreadPool::globalInstance(),
        [layer = std::move(layer)] {
          return std::visit(
              core::Overloaded{
                  [](const StationLayer& stations) {
                    return io::session_load(*stations.data()->table);
                  },
                  [](const HwmLayer& marks) {
                    return io::session_load(marks.data()->content.marks);
                  }},
              layer.content);
        },
        [](fetch::Thrown) noexcept { return std::uint64_t{0}; })
        .then(this, [this, id](QFuture<std::uint64_t> load) {
          if (const auto of = loads_.find(id); of != loads_.end()) {
            of->second = providers::take_finished(load);
            check_size();
          }
        });
  }
  check_size();
}

void Sessions::check_size() {
  const std::uint64_t all = std::transform_reduce(
      loads_.begin(), loads_.end(), std::uint64_t{0}, std::plus{},
      [](const auto& load) { return load.second.value_or(0); });
  const bool too_large = all > services_.largest;
  if (not std::exchange(told_too_large_, too_large) and too_large) {
    services_.toasts.post(
        untied(Toast::Kind::warning, session_words::too_large()));
  }
}

}  // namespace mov::app
