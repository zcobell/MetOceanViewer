// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/secret_store.hpp"

#include <QFuture>
#include <QObject>
#include <QPromise>
#include <QStandardPaths>
#include <QString>
#include <expected>
#include <filesystem>
#include <memory>
#include <optional>
#include <string_view>
#include <system_error>
#include <utility>

#include "mov/app/detail/keychain_thread.hpp"
#include "mov/app/keychain.hpp"
#include "mov/core/ascii.hpp"
#include "mov/io/error.hpp"
#include "mov/io/key_file.hpp"

namespace mov::app {

// ---- Secret -------------------------------------------------------------

std::optional<Secret> Secret::make(std::string_view text) {
  const std::string_view trimmed = core::ascii::trim(text);
  if (trimmed.empty() or trimmed.size() > max_bytes) {
    return std::nullopt;
  }
  return Secret{std::string{trimmed}};
}

std::string_view account_name(SecretName name) noexcept {
  switch (name) {
    case SecretName::usgs_api_key:
      return "usgs-api-key";
    case SecretName::mapbox_token:
      break;
  }
  return "mapbox-token";
}

// ---- no keychain ------------------------------------------------------------

namespace {

class NoKeychain final : public Keychain {
 public:
  void read(QObject& /*host*/, const QString& /*account*/, Done done) override {
    done(absent());
  }
  void write(QObject& /*host*/, const QString& /*account*/,
             const Secret& /*secret*/, Done done) override {
    done(absent());
  }
  void remove(QObject& /*host*/, const QString& /*account*/,
              Done done) override {
    done(absent());
  }

 private:
  static KeychainAnswer absent() {
    return KeychainAnswer{.status = KeychainStatus::unavailable,
                          .detail = "no keychain is used"};
  }
};

}  // namespace

std::shared_ptr<Keychain> make_no_keychain() {
  return std::make_shared<NoKeychain>();
}

// ---- the store ------------------------------------------------------------

struct SecretStore::Shared {
  std::shared_ptr<Keychain> keychain;
  std::filesystem::path fallback_dir;

  [[nodiscard]] std::filesystem::path file(SecretName name) const {
    return fallback_dir / std::filesystem::path{account_name(name)};
  }
};

namespace {

using ReadResult = std::expected<SecretRead, SecretError>;
using WriteResult = std::expected<SecretStorage, SecretError>;
using RemoveResult = std::expected<void, SecretError>;

template <class T>
using Promise = std::shared_ptr<QPromise<T>>;

template <class T>
void settle(QPromise<T>& promise, T value) {
  promise.addResult(std::move(value));
  promise.finish();
}

QString account(SecretName name) {
  const std::string_view text = account_name(name);
  return QString::fromLatin1(text.data(), static_cast<qsizetype>(text.size()));
}

// Runs `op(host, promise)` on the keychain thread. When it cannot be posted
// (the application is going), the promise is released unfinished here and
// its destructor finishes the future cancelled.
template <class T, class Op>
QFuture<T> run_on_keychain_thread(Op op) {
  auto promise = std::make_shared<QPromise<T>>();
  promise->start();
  QFuture<T> future = promise->future();
  static_cast<void>(detail::post_to_keychain_thread(
      [promise, op = std::move(op)](QObject& host) { op(host, promise); }));
  return future;
}

// ---- the fallback file (on the keychain thread) ---------------------------

bool missing(const io::KeyFileError& error) {
  return error.code == io::KeyFileErrc::cannot_read and
         error.error == std::errc::no_such_file_or_directory;
}

// The secret in the file; none when there is no file or it holds only white
// space.
std::expected<std::optional<Secret>, io::KeyFileError> read_file(
    const std::filesystem::path& path) {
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

std::expected<void, io::FileError> write_file(const std::filesystem::path& path,
                                              const Secret& secret) {
  std::error_code ec;
  std::filesystem::create_directories(path.parent_path(), ec);
  if (ec) {
    return std::unexpected{io::FileError{
        .op = io::FileOp::create, .path = path.parent_path(), .ec = ec}};
  }
  return io::write_key_file(path, secret.reveal());
}

std::expected<void, io::FileError> remove_file(
    const std::filesystem::path& path) {
  std::error_code ec;
  std::filesystem::remove(path, ec);  // a missing file is no error
  if (ec) {
    return std::unexpected{
        io::FileError{.op = io::FileOp::remove, .path = path, .ec = ec}};
  }
  return {};
}

// ---- the policy (docs/gui-design.md §4.12) --------------------------------

ReadResult from_file(const std::filesystem::path& path,
                     SecretStorage storage_if_none) {
  auto secret = read_file(path);
  if (not secret) {
    return std::unexpected{SecretError{secret.error()}};
  }
  if (not *secret) {
    return SecretRead{.secret = std::nullopt, .storage = storage_if_none};
  }
  return SecretRead{.secret = std::move(*secret),
                    .storage = SecretStorage::file};
}

ReadResult after_read(const std::filesystem::path& path,
                      KeychainAnswer answer) {
  switch (answer.status) {
    case KeychainStatus::ok:
      if (answer.secret) {
        return SecretRead{.secret = std::move(answer.secret),
                          .storage = SecretStorage::keychain};
      }
      // An empty entry: nothing stored.
      [[fallthrough]];
    case KeychainStatus::not_found:
      // A key kept in the file while no keychain worked.
      return from_file(path, SecretStorage::keychain);
    case KeychainStatus::unavailable:
      return from_file(path, SecretStorage::file);
    case KeychainStatus::refused:
      break;
    case KeychainStatus::failed:
      return std::unexpected{
          SecretError{KeychainFailed{.detail = std::move(answer.detail)}}};
  }
  return std::unexpected{
      SecretError{KeychainRefused{.detail = std::move(answer.detail)}}};
}

WriteResult after_write(const std::filesystem::path& path, const Secret& secret,
                        KeychainAnswer answer) {
  switch (answer.status) {
    case KeychainStatus::ok:
      return remove_file(path)
          .transform([] { return SecretStorage::keychain; })
          .transform_error([](io::FileError e) { return SecretError{e}; });
    case KeychainStatus::unavailable:
      return write_file(path, secret)
          .transform([] { return SecretStorage::file; })
          .transform_error([](io::FileError e) { return SecretError{e}; });
    case KeychainStatus::refused:
      break;
    case KeychainStatus::not_found:
    case KeychainStatus::failed:
      return std::unexpected{
          SecretError{KeychainFailed{.detail = std::move(answer.detail)}}};
  }
  return std::unexpected{
      SecretError{KeychainRefused{.detail = std::move(answer.detail)}}};
}

RemoveResult after_remove(const std::filesystem::path& path,
                          KeychainAnswer answer) {
  auto removed = remove_file(path);
  switch (answer.status) {
    case KeychainStatus::ok:
    case KeychainStatus::not_found:
    case KeychainStatus::unavailable:
      return removed.transform_error(
          [](io::FileError e) { return SecretError{e}; });
    case KeychainStatus::refused:
      break;
    case KeychainStatus::failed:
      return std::unexpected{
          SecretError{KeychainFailed{.detail = std::move(answer.detail)}}};
  }
  return std::unexpected{
      SecretError{KeychainRefused{.detail = std::move(answer.detail)}}};
}

}  // namespace

SecretStoreOptions application_secret_store_options() {
  const QString root =
      QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
  return SecretStoreOptions{
      .keychain = make_system_keychain(
          QStringLiteral("io.github.zcobell.metoceanviewer")),
      .fallback_dir = std::filesystem::path{root.toStdU16String()}};
}

SecretStore::SecretStore(SecretStoreOptions options)
    : shared_{std::make_shared<const Shared>(Shared{
          .keychain = options.keychain != nullptr ? std::move(options.keychain)
                                                  : make_no_keychain(),
          .fallback_dir = std::move(options.fallback_dir)})} {}

std::filesystem::path SecretStore::fallback_path(SecretName name) const {
  return shared_->file(name);
}

QFuture<std::expected<SecretRead, SecretError>> SecretStore::read(
    SecretName name) const {
  return run_on_keychain_thread<ReadResult>(
      [shared = shared_, name](QObject& host, const Promise<ReadResult>& p) {
        shared->keychain->read(
            host, account(name), [shared, name, p](KeychainAnswer answer) {
              settle(*p, after_read(shared->file(name), std::move(answer)));
            });
      });
}

QFuture<std::expected<SecretStorage, SecretError>> SecretStore::write(
    SecretName name, Secret secret) const {
  return run_on_keychain_thread<WriteResult>(
      [shared = shared_, name, secret = std::move(secret)](
          QObject& host, const Promise<WriteResult>& p) {
        shared->keychain->write(
            host, account(name), secret,
            [shared, name, secret, p](KeychainAnswer answer) {
              settle(*p, after_write(shared->file(name), secret,
                                     std::move(answer)));
            });
      });
}

QFuture<std::expected<void, SecretError>> SecretStore::remove(
    SecretName name) const {
  return run_on_keychain_thread<RemoveResult>(
      [shared = shared_, name](QObject& host, const Promise<RemoveResult>& p) {
        shared->keychain->remove(
            host, account(name), [shared, name, p](KeychainAnswer answer) {
              settle(*p, after_remove(shared->file(name), std::move(answer)));
            });
      });
}

}  // namespace mov::app
