// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/secret_store.hpp"

#include <QByteArrayView>
#include <QFileInfo>
#include <QFuture>
#include <QLatin1StringView>
#include <QObject>
#include <QPromise>
#include <QStandardPaths>
#include <QString>
#include <QtCore/QtGlobal>
#include <atomic>
#include <expected>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string_view>
#include <system_error>
#include <utility>

#include "mov/app/detail/keychain.hpp"
#include "mov/app/detail/keychain_thread.hpp"
#include "mov/app/mapbox_token.hpp"
#include "mov/core/ascii.hpp"
#include "mov/io/error.hpp"
#include "mov/io/key_file.hpp"
#include "mov/providers/api_key.hpp"

namespace mov::app {

namespace fs = std::filesystem;
using detail::KeychainAnswer;
using detail::KeychainStatus;
using detail::Secret;
using detail::SecretName;

// ---- Secret
// ------------------------------------------------------------------

std::optional<Secret> detail::Secret::make(std::string_view text) {
  const std::string_view trimmed = core::ascii::trim(text);
  if (trimmed.empty() or trimmed.size() > max_bytes) {
    return std::nullopt;
  }
  return Secret{Checked{}, std::string{trimmed}};
}

// ---- the store's state -----------------------------------------------------

struct SecretStore::Shared {
  std::unique_ptr<detail::Keychain> keychain;
  std::optional<fs::path> fallback_dir;
  /// The keychain has answered ok or not found (decision 94): from then on
  /// no answer makes the store use its file. Set on the keychain thread,
  /// read there.
  std::atomic<bool> keychain_answered{false};

  [[nodiscard]] std::optional<fs::path> file(SecretName name) const {
    return fallback_dir.transform([name](const fs::path& dir) {
      return dir / fs::path{detail::account_name(name)};
    });
  }
};

namespace {

using Shared = SecretStore::Shared;
using SecretRead = std::expected<StoredSecret<Secret>, SecretReadError>;

// ---- the fallback file (on the keychain thread)
// ------------------------------

[[nodiscard]] bool missing(const io::KeyFileError& error) {
  return error.code == io::KeyFileErrc::cannot_read and
         error.error == std::errc::no_such_file_or_directory;
}

// The secret in the file; none when there is no file or it holds only white
// space.
[[nodiscard]] std::expected<std::optional<Secret>, io::KeyFileError> read_file(
    const fs::path& path) {
  auto text = io::read_key_file(path);
  if (not text) {
    if (missing(text.error())) {
      return std::nullopt;
    }
    return std::unexpected{text.error()};
  }
  if (core::ascii::trim(*text).empty()) {
    return std::nullopt;
  }
  auto secret = Secret::make(*text);
  if (not secret) {
    return std::unexpected{
        io::KeyFileError{.code = io::KeyFileErrc::too_large}};
  }
  return secret;
}

[[nodiscard]] std::expected<io::KeyFileWritten, io::FileError> write_file(
    const fs::path& path, const Secret& secret) {
  std::error_code ec;
  fs::create_directories(path.parent_path(), ec);
  if (ec) {
    return std::unexpected{io::FileError{
        .op = io::FileOp::create, .path = path.parent_path(), .ec = ec}};
  }
  return io::write_key_file(path, secret.reveal());
}

// Removes the file; no file (or no directory) is no error.
[[nodiscard]] std::expected<void, io::FileError> remove_file(
    const std::optional<fs::path>& path) {
  if (not path) {
    return {};
  }
  std::error_code ec;
  fs::remove(*path, ec);
  if (ec) {
    return std::unexpected{
        io::FileError{.op = io::FileOp::remove, .path = *path, .ec = ec}};
  }
  return {};
}

// ---- the policy (docs/gui-design.md §4.12, decision 94) ---------------------

// Records an answer that shows the keychain works.
void note(Shared& shared, const KeychainAnswer& answer) {
  if (answer.status == KeychainStatus::ok or
      answer.status == KeychainStatus::not_found) {
    shared.keychain_answered.store(true);
  }
}

// Whether this answer lets the store use its file: no backend exists, and
// none has answered before.
[[nodiscard]] bool no_keychain(const Shared& shared,
                               const KeychainAnswer& answer) {
  return answer.status == KeychainStatus::unavailable and
         not shared.keychain_answered.load();
}

[[nodiscard]] KeychainFailed failed_of(KeychainAnswer& answer) {
  return KeychainFailed{.detail = std::move(answer.detail)};
}

[[nodiscard]] SecretRead from_file(const std::optional<fs::path>& path,
                                   SecretStorage storage_if_none) {
  if (not path) {
    return StoredSecret<Secret>{.value = std::nullopt,
                                .storage = storage_if_none};
  }
  auto secret = read_file(*path);
  if (not secret) {
    return std::unexpected{SecretReadError{secret.error()}};
  }
  if (not *secret) {
    return StoredSecret<Secret>{.value = std::nullopt,
                                .storage = storage_if_none};
  }
  return StoredSecret<Secret>{.value = std::move(*secret),
                              .storage = SecretStorage::file};
}

[[nodiscard]] SecretRead after_read(Shared& shared, SecretName name,
                                    KeychainAnswer answer) {
  note(shared, answer);
  const std::optional<fs::path> file = shared.file(name);
  switch (answer.status) {
    case KeychainStatus::ok:
      if (answer.secret) {
        // A plain-text copy from a time without a keychain goes now.
        auto removed = remove_file(file);
        return StoredSecret<Secret>{
            .value = std::move(answer.secret),
            .storage = SecretStorage::keychain,
            .plain_copy_left = removed
                                   ? std::nullopt
                                   : std::optional{std::move(removed).error()}};
      }
      [[fallthrough]];  // an empty entry: nothing stored
    case KeychainStatus::not_found:
      // A key kept in the file while no keychain worked.
      return from_file(file, SecretStorage::keychain);
    case KeychainStatus::unavailable:
      if (no_keychain(shared, answer)) {
        return from_file(file, SecretStorage::file);
      }
      return std::unexpected{SecretReadError{failed_of(answer)}};
    case KeychainStatus::refused:
      break;
    case KeychainStatus::failed:
      return std::unexpected{SecretReadError{failed_of(answer)}};
  }
  return std::unexpected{
      SecretReadError{KeychainRefused{.detail = std::move(answer.detail)}}};
}

using WriteResult = std::expected<SecretWritten, SecretWriteError>;

[[nodiscard]] WriteResult to_file(const std::optional<fs::path>& path,
                                  const Secret& secret) {
  if (not path) {
    return std::unexpected{SecretWriteError{NoFallbackDirectory{}}};
  }
  auto written = write_file(*path, secret);
  if (not written) {
    return std::unexpected{SecretWriteError{std::move(written).error()}};
  }
  return SecretWritten{.storage = SecretStorage::file,
                       .not_durable = std::move(written->not_durable)};
}

[[nodiscard]] WriteResult after_write(Shared& shared, SecretName name,
                                      const Secret& secret,
                                      KeychainAnswer answer) {
  note(shared, answer);
  const std::optional<fs::path> file = shared.file(name);
  switch (answer.status) {
    case KeychainStatus::ok: {
      auto removed = remove_file(file);
      return SecretWritten{
          .storage = SecretStorage::keychain,
          .plain_copy_left = removed
                                 ? std::nullopt
                                 : std::optional{std::move(removed).error()}};
    }
    case KeychainStatus::unavailable:
      if (no_keychain(shared, answer)) {
        return to_file(file, secret);
      }
      return std::unexpected{SecretWriteError{failed_of(answer)}};
    case KeychainStatus::refused:
      break;
    case KeychainStatus::not_found:  // no keychain should answer a write so
    case KeychainStatus::failed:
      return std::unexpected{SecretWriteError{failed_of(answer)}};
  }
  return std::unexpected{
      SecretWriteError{KeychainRefused{.detail = std::move(answer.detail)}}};
}

using RemoveResult = std::expected<void, SecretRemoveError>;

[[nodiscard]] RemoveResult after_remove(Shared& shared, SecretName name,
                                        KeychainAnswer answer) {
  note(shared, answer);
  auto removed = remove_file(shared.file(name));
  switch (answer.status) {
    case KeychainStatus::ok:
    case KeychainStatus::not_found:
      break;
    case KeychainStatus::unavailable:
      if (not no_keychain(shared, answer)) {
        return std::unexpected{SecretRemoveError{failed_of(answer)}};
      }
      break;
    case KeychainStatus::refused:
      return std::unexpected{SecretRemoveError{
          KeychainRefused{.detail = std::move(answer.detail)}}};
    case KeychainStatus::failed:
      return std::unexpected{SecretRemoveError{failed_of(answer)}};
  }
  return removed.transform_error(
      [](io::FileError e) { return SecretRemoveError{std::move(e)}; });
}

// What a read found, as the typed value: StoredSecretInvalid when the text
// is not one.
template <class T, class Make>
[[nodiscard]] std::expected<StoredSecret<T>, SecretReadError> typed(
    SecretRead read, Make make) {
  if (not read) {
    return std::unexpected{std::move(read).error()};
  }
  const std::optional<Secret>& text = read->value;
  if (not text) {
    return StoredSecret<T>{.value = std::nullopt,
                           .storage = read->storage,
                           .plain_copy_left = std::move(read->plain_copy_left)};
  }
  auto value = make(text->reveal());
  if (not value) {
    return std::unexpected{
        SecretReadError{StoredSecretInvalid{.storage = read->storage}}};
  }
  return StoredSecret<T>{.value = *std::move(value),
                         .storage = read->storage,
                         .plain_copy_left = std::move(read->plain_copy_left)};
}

[[nodiscard]] QString account(SecretName name) {
  return QString{QLatin1StringView{QByteArrayView{detail::account_name(name)}}};
}

}  // namespace

// ---- an operation on the keychain thread ------------------------------------

namespace detail {

/// What SecretControl sees of an operation.
class SecretTaskState {
 public:
  SecretTaskState() = default;
  SecretTaskState(const SecretTaskState&) = delete;
  SecretTaskState& operator=(const SecretTaskState&) = delete;
  SecretTaskState(SecretTaskState&&) = delete;
  SecretTaskState& operator=(SecretTaskState&&) = delete;
  virtual ~SecretTaskState() = default;

  virtual void cancel() noexcept = 0;
  [[nodiscard]] SecretTaskStage stage() const noexcept { return stage_.load(); }

 protected:
  std::atomic<SecretTaskStage> stage_{SecretTaskStage::queued};
};

}  // namespace detail

namespace {

// One keychain job and the handling of its answer, with its future. The
// future is settled once: by the answer, or by a cancellation (the caller's,
// or the queue's at shutdown), whichever comes first.
template <class R>
class Operation final : public detail::KeychainTask,
                        public detail::SecretTaskState,
                        public std::enable_shared_from_this<Operation<R>> {
 public:
  using StartJob =
      std::function<void(QObject& host, detail::Keychain::Done done)>;
  using Handle = std::function<R(KeychainAnswer)>;

  Operation(StartJob start_job, Handle handle)
      : start_job_{std::move(start_job)}, handle_{std::move(handle)} {
    promise_.start();
  }

  [[nodiscard]] QFuture<R> future() { return promise_.future(); }

  void start(QObject& host, std::function<void()> next) noexcept override {
    if (settled_.load()) {
      stage_.store(SecretTaskStage::done);
      next();  // cancelled while queued: skipped
      return;
    }
    stage_.store(SecretTaskStage::running);
    try {
      start_job_(
          host, [self = this->shared_from_this(), next](KeychainAnswer answer) {
            self->answered(std::move(answer));
            next();
          });
    } catch (...) {
      // Nothing of it runs: cancelled, and the queue goes on.
      qWarning("keychain: an operation failed to start; cancelled");
      stage_.store(SecretTaskStage::done);
      cancel();
      next();
    }
  }

  void abandon() noexcept override {
    stage_.store(SecretTaskStage::done);
    cancel();
  }

  void cancel() noexcept override {
    if (settled_.exchange(true)) {
      return;
    }
    promise_.future().cancel();
    promise_.finish();
  }

 private:
  // On the keychain thread: the policy's result, unless cancelled first.
  // The stage is done before this finishes the future, so whoever sees the
  // future finished sees the job done.
  void answered(KeychainAnswer answer) noexcept {
    try {
      R result = handle_(std::move(answer));
      if (not settled_.exchange(true)) {
        promise_.addResult(std::move(result));
        stage_.store(SecretTaskStage::done);
        promise_.finish();
        return;
      }
    } catch (...) {
      qWarning("keychain: handling an answer failed; cancelled");
      stage_.store(SecretTaskStage::done);
      cancel();
      return;
    }
    stage_.store(SecretTaskStage::done);  // cancelled first: dropped
  }

  StartJob start_job_;
  Handle handle_;
  QPromise<R> promise_;
  std::atomic<bool> settled_{false};
};

// Queues the operation; one that cannot be queued (the application is
// going) is cancelled at once.
template <class R>
[[nodiscard]] SecretTask<R> run(typename Operation<R>::StartJob start_job,
                                typename Operation<R>::Handle handle) {
  auto operation =
      std::make_shared<Operation<R>>(std::move(start_job), std::move(handle));
  QFuture<R> future = operation->future();
  if (not detail::post_to_keychain_thread(operation)) {
    operation->cancel();
  }
  return SecretTask<R>{.result = std::move(future),
                       .control = SecretControl{std::move(operation)}};
}

}  // namespace

// ---- SecretControl, the options and the store
// --------------------------------

void SecretControl::cancel() const noexcept {
  if (state_) {
    state_->cancel();
  }
}

SecretTaskStage SecretControl::stage() const noexcept {
  return state_ ? state_->stage() : SecretTaskStage::done;
}

SecretStoreOptions SecretStoreOptions::for_user() {
  const QString dir =
      QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
  std::optional<fs::path> fallback;
  if (not dir.isEmpty()) {
    fs::path path = QFileInfo{dir}.filesystemFilePath();
    if (path.is_absolute()) {
      fallback = std::move(path);
    }
  }
  return for_service(QStringLiteral("io.github.zcobell.metoceanviewer"),
                     std::move(fallback));
}

SecretStoreOptions SecretStoreOptions::for_service(
    QString service, std::optional<fs::path> fallback_dir) {
  return SecretStoreOptions{
      .keychain = detail::make_system_keychain(std::move(service)),
      .fallback_dir = std::move(fallback_dir)};
}

SecretStoreOptions SecretStoreOptions::files_only(fs::path dir) {
  return SecretStoreOptions{.keychain = detail::make_no_keychain(),
                            .fallback_dir = std::move(dir)};
}

SecretStore::SecretStore(SecretStoreOptions options) {
  if (options.keychain == nullptr) {
    qFatal("SecretStore: SecretStoreOptions::keychain is not set");
  }
  shared_ = std::make_shared<Shared>();
  shared_->keychain = std::move(options.keychain);
  shared_->fallback_dir = std::move(options.fallback_dir);
}

const std::optional<fs::path>& SecretStore::fallback_dir() const noexcept {
  return shared_->fallback_dir;
}

namespace {

// The operations of one secret; reads typed by `make`.
template <class T, class Make>
[[nodiscard]] SecretTask<std::expected<StoredSecret<T>, SecretReadError>>
read_typed(const std::shared_ptr<Shared>& shared, SecretName name, Make make) {
  using R = std::expected<StoredSecret<T>, SecretReadError>;
  return run<R>(
      [shared, name](QObject& host, detail::Keychain::Done done) {
        shared->keychain->read(host, account(name), std::move(done));
      },
      [shared, name, make](KeychainAnswer answer) {
        return typed<T>(after_read(*shared, name, std::move(answer)), make);
      });
}

[[nodiscard]] SecretTask<WriteResult> write_secret(
    const std::shared_ptr<Shared>& shared, SecretName name, Secret secret) {
  auto kept = std::make_shared<const Secret>(std::move(secret));
  return run<WriteResult>(
      [shared, name, kept](QObject& host, detail::Keychain::Done done) {
        shared->keychain->write(host, account(name), *kept, std::move(done));
      },
      [shared, name, kept](KeychainAnswer answer) {
        return after_write(*shared, name, *kept, std::move(answer));
      });
}

[[nodiscard]] SecretTask<RemoveResult> remove_secret(
    const std::shared_ptr<Shared>& shared, SecretName name) {
  return run<RemoveResult>(
      [shared, name](QObject& host, detail::Keychain::Done done) {
        shared->keychain->remove(host, account(name), std::move(done));
      },
      [shared, name](KeychainAnswer answer) {
        return after_remove(*shared, name, std::move(answer));
      });
}

}  // namespace

SecretTask<SecretStore::UsgsKeyRead> SecretStore::read_usgs_key() const {
  return read_typed<providers::ApiKey>(
      shared_, SecretName::usgs_api_key,
      [](std::string_view text) { return providers::ApiKey::make(text); });
}

SecretTask<SecretStore::Write> SecretStore::write_usgs_key(
    const providers::ApiKey& key) const {
  // The second place that reveals the key (PD §8): to the keychain or the
  // owner-only file, never to a log.
  return write_secret(shared_, SecretName::usgs_api_key, Secret{key});
}

SecretTask<SecretStore::Remove> SecretStore::remove_usgs_key() const {
  return remove_secret(shared_, SecretName::usgs_api_key);
}

SecretTask<SecretStore::MapboxTokenRead> SecretStore::read_mapbox_token()
    const {
  return read_typed<MapboxToken>(
      shared_, SecretName::mapbox_token,
      [](std::string_view text) { return MapboxToken::make(text); });
}

SecretTask<SecretStore::Write> SecretStore::write_mapbox_token(
    const MapboxToken& token) const {
  return write_secret(shared_, SecretName::mapbox_token, Secret{token});
}

SecretTask<SecretStore::Remove> SecretStore::remove_mapbox_token() const {
  return remove_secret(shared_, SecretName::mapbox_token);
}

}  // namespace mov::app
