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

#include <QObject>
#include <QString>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "mov/app/keychain.hpp"
#include "mov/core/ascii.hpp"

namespace mov::app {

namespace detail {

KeychainStatus keychain_status(QKeychain::Error error) noexcept {
  switch (error) {
    case QKeychain::NoError:
      return KeychainStatus::ok;
    case QKeychain::EntryNotFound:
      return KeychainStatus::not_found;
    case QKeychain::AccessDeniedByUser:
    case QKeychain::AccessDenied:
      return KeychainStatus::refused;
    case QKeychain::CouldNotDeleteEntry:
      return KeychainStatus::failed;
    case QKeychain::NoBackendAvailable:
    case QKeychain::NotImplemented:
    case QKeychain::OtherError:
      break;
  }
  return KeychainStatus::unavailable;
}

}  // namespace detail

namespace {

KeychainAnswer answer_of(const QKeychain::Job& job) {
  return KeychainAnswer{.status = detail::keychain_status(job.error()),
                        .secret = std::nullopt,
                        .detail = job.errorString().toStdString()};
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

  void read(QObject& host, const QString& account, Done done) override {
    // Owned by `host` (its parent) until it deletes itself.
    auto* job = new QKeychain::ReadPasswordJob(service_, &host);
    start(*job, account, std::move(done), [](const QKeychain::Job& finished) {
      KeychainAnswer answer = answer_of(finished);
      if (answer.status != KeychainStatus::ok) {
        return answer;
      }
      const auto* read =
          qobject_cast<const QKeychain::ReadPasswordJob*>(&finished);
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
    });
  }

  void write(QObject& host, const QString& account, const Secret& secret,
             Done done) override {
    auto* job = new QKeychain::WritePasswordJob(service_, &host);
    const std::string_view text = secret.reveal();
    job->setTextData(
        QString::fromUtf8(text.data(), static_cast<qsizetype>(text.size())));
    start(*job, account, std::move(done), answer_of);
  }

  void remove(QObject& host, const QString& account, Done done) override {
    auto* job = new QKeychain::DeletePasswordJob(service_, &host);
    start(*job, account, std::move(done), answer_of);
  }

 private:
  QString service_;
};

}  // namespace

std::shared_ptr<Keychain> make_system_keychain(QString service) {
  return std::make_shared<QtKeychain>(std::move(service));
}

}  // namespace mov::app
