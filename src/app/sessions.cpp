// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/sessions.hpp"

#include <QFuture>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QThreadPool>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <ranges>
#include <string>
#include <system_error>
#include <utility>
#include <variant>
#include <vector>

#include "mov/app/add_data.hpp"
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
#include "mov/core/to_vector.hpp"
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
  return running_ and running_->kind == Kind::opening;
}

bool Sessions::saving() const noexcept {
  return running_ and running_->kind == Kind::saving;
}

std::optional<Sessions::Losses> Sessions::at_stake() const {
  Losses now{.work = work(),
             .changed = changed(),
             .files = services_.parts.files.unfinished()};
  return now.changed or not now.files.empty() ? std::optional{std::move(now)}
                                              : std::nullopt;
}

bool Sessions::covers(const Losses& agreed, const Losses& now) {
  return (is_same_work(agreed.work, now.work) or not now.changed) and
         std::ranges::all_of(now.files, [&agreed](std::uint64_t file) {
           return std::ranges::contains(agreed.files, file);
         });
}

void Sessions::check() {
  const bool now = changed();
  if (std::exchange(told_changed_, now) != now) {
    Q_EMIT changedChanged();
  }
}

bool Sessions::set_file(SessionFileState file, std::optional<FileStamp> stamp,
                        view::TypeStates types) {
  stamp_ = stamp;
  types_ = std::move(types);
  const SessionFileState old = std::exchange(file_, std::move(file));
  services_.parts.camera.set_remembering(not has_file());
  return file_ != old;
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

const Sessions::Running& Sessions::start(Kind kind,
                                         std::filesystem::path path) {
  abandon();
  progress_timer_->start(progress_delay);
  return running_.emplace(
      Running{.generation = generation_,
              .kind = kind,
              .path = std::move(path),
              .stop = std::make_shared<std::atomic<bool>>(false)});
}

void Sessions::abandon() {
  withdraw(RequestGeneration{generation_});
  ++generation_;
  question_.reset();
  next_read_ = nullptr;
  progress_timer_->stop();
  if (running_) {
    running_->stop->store(true);
    running_.reset();
  }
}

const Sessions::Running* Sessions::run_of(
    std::uint64_t generation) const noexcept {
  return running_ and running_->generation == generation ? &*running_ : nullptr;
}

void Sessions::finish(std::uint64_t generation) {
  if (run_of(generation) != nullptr) {
    running_.reset();
  }
}

void Sessions::tell_busy() {
  const Busy now{.opening = opening(), .saving = saving()};
  if (std::exchange(told_busy_, now) != now) {
    Q_EMIT busyChanged();
  }
}

void Sessions::cancel() {
  if (opening()) {
    abandon();
  } else if (running_) {
    // It may be past its last look at the flag: its end tells.
    running_->stop->store(true);
  }
  tell_busy();
}

// ---- Open ----

void Sessions::open(std::filesystem::path path) {
  if (saving()) {
    services_.toasts.post(
        untied(Toast::Kind::info, session_words::wait_for_save()));
    return;
  }
  if (auto loses = at_stake()) {
    ask(std::move(path), std::move(loses));
    tell_busy();
  } else {
    read(std::move(path), std::nullopt);
  }
}

void Sessions::read(std::filesystem::path path, std::optional<Losses> agreed) {
  const Running run = start(Kind::opening, std::move(path));
  tell_busy();
  if (run_of(run.generation) == nullptr) {
    return;  // a slot has started another, or none
  }
  if (reading_) {
    next_read_ = [this, run, agreed = std::move(agreed)] {
      post_read(run, agreed);
    };
  } else {
    post_read(run, std::move(agreed));
  }
}

void Sessions::post_read(const Running& run, std::optional<Losses> agreed) {
  reading_ = true;
  // Nothing may follow: the pool can be done already, and all of it runs here.
  // The analyzer does not see that the future keeps what follows it.
  // NOLINTNEXTLINE(clang-analyzer-cplusplus.NewDeleteLeaks)
  providers::run_guarded(
      *QThreadPool::globalInstance(),
      [path = run.path, stop = token_of(run.stop),
       ids = services_.parts.layers.reserve_ids<io::session_limits::layers>(),
       on_step = services_.on_step] {
        return read_file(path, ids, stop, on_step);
      },
      [](fetch::Thrown thrown) noexcept -> QueuedRead<Opened> {
        return std::unexpected{ReadError{thrown}};
      })
      .then(this,
            [this, generation = run.generation,
             agreed = std::move(agreed)](QFuture<QueuedRead<Opened>> read) {
              on_read(generation, agreed, providers::take_finished(read));
            });
}

QueuedRead<Sessions::Opened> Sessions::read_file(
    const std::filesystem::path& path, const LayerIds& ids,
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

void Sessions::on_read(std::uint64_t generation,
                       const std::optional<Losses>& agreed,
                       QueuedRead<Opened> read) {
  reading_ = false;
  const Running* const run = run_of(generation);
  if (run == nullptr) {
    drop_on_pool(std::move(read));
    if (const auto next = std::exchange(next_read_, nullptr)) {
      next();
    }
    return;
  }
  progress_timer_->stop();
  // It runs until all is in place: no slot can save half of it.
  end_open(run->path, agreed, std::move(read));
  finish(generation);
  tell_busy();
}

void Sessions::end_open(std::filesystem::path path,
                        const std::optional<Losses>& agreed,
                        QueuedRead<Opened> read) {
  if (not read) {
    show(Toast::Kind::error, session_words::not_opened(path, read.error()));
    return;
  }
  auto now = at_stake();
  if (now and not(agreed and covers(*agreed, *now))) {
    drop_on_pool(std::move(read));
    ask(std::move(path), std::move(now));
    return;
  }
  const QString lost = read->lost;
  install(std::move(*read->session),
          lost.isEmpty()
              ? SessionFileState{SavedIn{.path = path}}
              : SessionFileState{OpenedInPart{.path = path, .lost = lost}},
          read->stamp);
  if (lost.isEmpty()) {
    show(Toast::Kind::info, session_words::opened(path));
  } else {
    show(Toast::Kind::warning, session_words::opened_in_part(path, lost));
  }
}

// As install_session().
// NOLINTNEXTLINE(bugprone-exception-escape)
void Sessions::install(PreparedSession session, SessionFileState file,
                       std::optional<FileStamp> stamp) noexcept {
  const std::optional<core::TimeRange> window = session.look.window;
  // First, for whoever asks has_file() while the rest is put in.
  const bool other = set_file(std::move(file), stamp, session.types);
  // They were weighed when they were built.
  shares_.clear();
  for (const LayerShare& of : session.shares) {
    shares_.emplace(of.id, of.share ? std::optional{*of.share} : std::nullopt);
  }
  install_session(services_.parts, std::move(session));
  window_ = window;
  show_window();
  // Not the file's: what the application makes of it at once is no change.
  saved_ = work();
  if (other) {
    Q_EMIT fileChanged();
  }
  check_.run();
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
    next.types = user.network_types;
  } else {
    next.look.camera = services_.parts.camera.position();
    next.types = work().work.types;
  }
  install(std::move(next), Untitled{}, std::nullopt);
  tell_busy();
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
  WorkNow now = work();
  CapturedSession captured = capture_session(services_.parts, types_);
  if (window_) {
    captured.state.look.window = window_;  // the chart does not have it yet
  }
  const view::SessionImprint imprint =
      imprint_of(services_.display, services_.clock.now());
  const Running run = start(Kind::saving, std::move(path));
  // Its slots can end no save, but only ask it to stop.
  tell_busy();
  // Nothing may follow, as in post_read().
  providers::run_guarded(
      *QThreadPool::globalInstance(),
      [path = run.path, expected, captured = std::move(captured), imprint,
       stop = token_of(run.stop),
       on_step = services_.on_step]() mutable -> SaveResult {
        const std::optional<FileStamp> there = stamp_of(path);
        if (expected and there and there != expected) {
          return ChangedOnDisk{};
        }
        on_step("convert");
        io::SessionFile file =
            view::to_file(completed(std::move(captured)), imprint);
        const QStringList left_out =
            session_words::names_of(io::take_answers_without_room(file));
        io::remove_abandoned_writes(path);
        on_step("write");
        return io::file_written(io::write_session(path, file, stop))
            .transform([&](io::FileWritten written) {
              return std::variant<Saved, ChangedOnDisk>{
                  Saved{.file = std::move(written),
                        .stamp = stamp_of(path),
                        .left_out = left_out}};
            })
            .transform_error(
                [](io::Error error) { return WriteError{std::move(error)}; });
      },
      [](fetch::Thrown thrown) noexcept -> SaveResult {
        return std::unexpected{WriteError{thrown}};
      })
      .then(this, [this, generation = run.generation,
                   now = std::move(now)](QFuture<SaveResult> written) {
        on_written(generation, now, providers::take_finished(written));
      });
}

void Sessions::on_written(std::uint64_t generation, WorkNow written,
                          const SaveResult& result) {
  const Running* const run = run_of(generation);
  if (run == nullptr) {
    return;
  }
  progress_timer_->stop();
  const End end = end_save(run->path, std::move(written), result);
  finish(generation);
  tell_busy();
  Q_EMIT saveEnded(end);
}

Sessions::End Sessions::end_save(std::filesystem::path path, WorkNow written,
                                 const SaveResult& result) {
  if (not result) {
    show(is_stopped(result.error()) ? Toast::Kind::info : Toast::Kind::error,
         session_words::not_saved(path, result.error()));
    return End::failed;
  }
  const auto* const saved = std::get_if<Saved>(&*result);
  if (saved == nullptr) {
    ask(std::move(path), std::nullopt);
    return End::failed;
  }
  saved_ = std::move(written);
  const bool other =
      set_file(SavedIn{.path = path}, saved->stamp, saved_.work.types);
  const bool durable = not saved->file.not_durable.has_value();
  show(durable and saved->left_out.isEmpty() ? Toast::Kind::success
                                             : Toast::Kind::warning,
       session_words::saved(
           path, {.bytes = saved->stamp.transform(
                      [](const FileStamp& s) { return std::uint64_t{s.size}; }),
                  .durable = durable,
                  .left_out = saved->left_out}));
  if (other) {
    Q_EMIT fileChanged();
  }
  check_.run();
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

void Sessions::ask(std::filesystem::path path, std::optional<Losses> loses) {
  abandon();
  show_question(question_.emplace(Question{.path = std::move(path),
                                           .asked = services_.clock.now(),
                                           .loses = std::move(loses)}));
}

void Sessions::show_question(const Question& question) {
  const auto& [path, asked, loses] = question;
  show(Toast::Kind::warning,
       loses
           ? session_words::ask_open(path, loses->changed, loses->files.size())
           : session_words::ask_replace(path),
       {loses ? ToastAction{.label = QStringLiteral("Open"), .id = open_action}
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
  const Question answered = std::move(question);
  question_.reset();
  if (not answered.loses) {
    write(answered.path, std::nullopt);
    return;
  }
  auto stake = at_stake();
  if (not stake or covers(*answered.loses, *stake)) {
    read(answered.path, std::move(stake));
  } else {
    ask(answered.path, std::move(stake));
  }
}

// ---- The size ----

void Sessions::weigh() {
  const ProjectLayerListModel& layers = services_.parts.layers;
  std::erase_if(shares_, [&layers](const auto& share) {
    return layers.find(share.first) == nullptr;
  });
  std::vector<view::LayerState> fresh = core::to_vector(
      layers.layers() | std::views::filter([this](const ProjectLayer& layer) {
        return not shares_.contains(layer.id);
      }) |
      std::views::transform(&state_of));
  if (not fresh.empty()) {
    std::ranges::for_each(fresh, [this](const view::LayerState& layer) {
      shares_.emplace(layer.id, std::nullopt);
    });
    providers::run_guarded(
        *QThreadPool::globalInstance(),
        [fresh = std::move(fresh)] {
          return core::to_vector(
              fresh | std::views::transform([](const view::LayerState& layer) {
                return LayerShare{.id = layer.id,
                                  .share = view::share_of(layer)};
              }));
        },
        // A save says it if there is still no memory then.
        [](fetch::Thrown) noexcept { return std::vector<LayerShare>{}; })
        .then(this, [this](QFuture<std::vector<LayerShare>> shares) {
          on_weighed(providers::take_finished(shares));
        });
  }
  check_size();
}

void Sessions::on_weighed(const std::vector<LayerShare>& shares) {
  // A loop: each has a toast of its own, or a place in the sum.
  for (const LayerShare& of : shares) {
    const ProjectLayer* const layer = services_.parts.layers.find(of.id);
    const auto known = shares_.find(of.id);
    if (layer == nullptr or known == shares_.end()) {
      continue;  // removed since
    }
    if (of.share) {
      known->second = *of.share;
    } else {
      services_.toasts.post(untied(
          Toast::Kind::warning,
          session_words::no_session_holds(layer->name, of.share.error())));
    }
  }
  check_size();
}

void Sessions::check_size() {
  const auto sum = [this](std::uint64_t io::SessionShare::* of) {
    return std::ranges::fold_left(
        shares_ | std::views::values |
            std::views::transform(
                [of](const std::optional<io::SessionShare>& share) {
                  return share ? (*share).*of : 0;
                }),
        std::uint64_t{0}, std::plus{});
  };
  const bool too_large =
      sum(&io::SessionShare::memory) > services_.largest or
      sum(&io::SessionShare::header) > io::session_limits::header_line_bytes;
  if (not std::exchange(told_too_large_, too_large) and too_large) {
    services_.toasts.post(
        untied(Toast::Kind::warning, session_words::too_large()));
  }
}

}  // namespace mov::app
