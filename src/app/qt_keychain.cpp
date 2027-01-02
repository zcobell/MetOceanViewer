// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The platform's keychain through QtKeychain (docs/gui-design.md §4.12).
// Every job is made, started and finished on the keychain thread: its
// parent is the thread's host object, and the connection to its finished
// signal has the job as its context, so the answer is handled there even
// where QtKeychain emits the signal on another thread (macOS emits it on
// the main thread).

#include "mov/app/detail/qt_keychain.hpp"

#include <qt6keychain/keychain.h>

#include <QByteArrayView>
#include <QObject>
#include <QString>
#include <QThread>
#include <QtCore/QtGlobal>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "mov/app/detail/keychain.hpp"
#include "mov/app/detail/keychain_thread.hpp"
#include "mov/core/ascii.hpp"

namespace mov::app::detail {

namespace {

// Decision 94, pinned.
using enum KeychainPlatform;
static_assert(keychain_status(QKeychain::NoError, "", apple) ==
              KeychainStatus::ok);
static_assert(keychain_status(QKeychain::EntryNotFound, "", windows) ==
              KeychainStatus::not_found);
static_assert(keychain_status(QKeychain::AccessDeniedByUser, "", apple) ==
              KeychainStatus::refused);
static_assert(keychain_status(QKeychain::AccessDenied, "", linux_desktop) ==
              KeychainStatus::refused);
static_assert(keychain_status(QKeychain::NoBackendAvailable, "", windows) ==
              KeychainStatus::unavailable);
static_assert(keychain_status(QKeychain::NotImplemented, "", apple) ==
              KeychainStatus::unavailable);
static_assert(keychain_status(QKeychain::CouldNotDeleteEntry, "",
                              linux_desktop) == KeychainStatus::failed);
static_assert(keychain_status(QKeychain::OtherError,
                              "Could not connect: No such file or directory",
                              linux_desktop) == KeychainStatus::unavailable);
static_assert(keychain_status(QKeychain::OtherError,
                              "Could not connect: No such file or directory",
                              apple) == KeychainStatus::failed);
static_assert(keychain_status(QKeychain::OtherError,
                              "GDBus.Error:org.freedesktop.DBus.Error."
                              "ServiceUnknown: not provided",
                              windows) == KeychainStatus::failed);
static_assert(keychain_status(QKeychain::OtherError,
                              "The name org.freedesktop.secrets was not "
                              "provided by any .service files",
                              linux_desktop) == KeychainStatus::unavailable);
static_assert(keychain_status(QKeychain::OtherError, "Timeout was reached",
                              linux_desktop) == KeychainStatus::failed);

// QtKeychain's job queue is a singleton on the thread of its first job
// (keychain_thread.hpp), so every job must start on the keychain thread,
// parented to its host: anything else is a bug that would hang every later
// job.
void require_keychain_thread(const QObject& host) {
  if (not on_keychain_thread() or host.thread() != QThread::currentThread()) {
    qFatal("keychain: a QtKeychain job made off the keychain thread");
  }
}

KeychainAnswer answer_of(const QKeychain::Job& job) {
  const std::string message = job.errorString().toStdString();
  return KeychainAnswer{
      .status = keychain_status(job.error(), message, this_platform),
      .secret = std::nullopt,
      .detail = message};
}

// A read's answer: its text, made a Secret.
KeychainAnswer read_answer(const QKeychain::Job& finished) {
  KeychainAnswer answer = answer_of(finished);
  if (answer.status != KeychainStatus::ok) {
    return answer;
  }
  const auto* read = qobject_cast<const QKeychain::ReadPasswordJob*>(&finished);
  const std::string text =
      read != nullptr ? read->textData().toStdString() : std::string{};
  answer.secret = Secret::make(text);
  if (answer.secret) {
    return answer;
  }
  // Not one this store wrote: nothing (white space), or too long.
  return core::ascii::trim(text).empty()
             ? KeychainAnswer{.status = KeychainStatus::not_found}
             : KeychainAnswer{.status = KeychainStatus::failed,
                              .detail = "the keychain entry is too long"};
}

// Hands the job's answer to `done` once it finishes, then starts it. The job
// deletes itself after its finished signal (autoDelete); if the keychain
// thread stops first, the host deletes it, and `done` with it, unrun.
template <class Answer>
void start(QKeychain::Job& job, const QString& account, Keychain::Done done,
           Answer answer) {
  job.setKey(account);
  job.setAutoDelete(true);
  QObject::connect(&job, &QKeychain::Job::finished, &job,
                   [done = std::move(done), answer = std::move(answer)](
                       QKeychain::Job* finished) { done(answer(*finished)); });
  job.start();
}

class QtKeychain final : public Keychain {
 public:
  explicit QtKeychain(QString service) : service_{std::move(service)} {}

  // The jobs are QObjects owned by `host`, their parent, until they delete
  // themselves: plan §7's "no new" allows a QObject made with its parent.
  void read(QObject& host, const QString& account, Done done) override {
    require_keychain_thread(host);
    // It deletes itself, or its parent, `host`, does.
    // NOLINTNEXTLINE(cppcoreguidelines-owning-memory)
    auto* job = new QKeychain::ReadPasswordJob(service_, &host);
    start(*job, account, std::move(done), read_answer);
  }

  void write(QObject& host, const QString& account, const Secret& secret,
             Done done) override {
    require_keychain_thread(host);
    // It deletes itself, or its parent, `host`, does.
    // NOLINTNEXTLINE(cppcoreguidelines-owning-memory)
    auto* job = new QKeychain::WritePasswordJob(service_, &host);
    job->setTextData(QString::fromUtf8(QByteArrayView{secret.reveal()}));
    start(*job, account, std::move(done), answer_of);
  }

  void remove(QObject& host, const QString& account, Done done) override {
    require_keychain_thread(host);
    // It deletes itself, or its parent, `host`, does.
    // NOLINTNEXTLINE(cppcoreguidelines-owning-memory)
    auto* job = new QKeychain::DeletePasswordJob(service_, &host);
    start(*job, account, std::move(done), answer_of);
  }

 private:
  QString service_;
};

}  // namespace

std::unique_ptr<Keychain> make_system_keychain(QString service) {
  return std::make_unique<QtKeychain>(std::move(service));
}

}  // namespace mov::app::detail
