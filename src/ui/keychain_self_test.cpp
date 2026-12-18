// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// --self-test=keychain (mov/ui/self_test.hpp, docs/packaging.md).

#include <QCoreApplication>
#include <QFileInfo>
#include <QMetaObject>
#include <QObject>
#include <QString>
#include <QTemporaryDir>
#include <QTimer>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <memory>
#include <optional>
#include <ostream>
#include <string>
#include <string_view>
#include <utility>
#include <variant>

#include "mov/app/secret_store.hpp"
#include "mov/io/error.hpp"
#include "mov/io/key_file.hpp"
#include "mov/providers/api_key.hpp"
#include "mov/ui/self_test.hpp"

namespace mov::ui {

namespace {

using namespace std::chrono_literals;

constexpr std::string_view test_key = "mov-self-test-key";

// What went wrong, for the report. Never the key.
[[nodiscard]] std::string describe(const app::KeychainRefused& e) {
  return "the keychain refused: " + e.detail;
}
[[nodiscard]] std::string describe(const app::KeychainFailed& e) {
  return "the keychain failed: " + e.detail;
}
[[nodiscard]] std::string describe(const io::FileError& e) {
  return "the plain-text file " + e.path.string() + ": " + e.ec.message();
}
[[nodiscard]] std::string describe(const io::KeyFileError& e) {
  return "the plain-text file was refused: " + e.error.message();
}
[[nodiscard]] std::string describe(const app::StoredSecretInvalid& /*e*/) {
  return "the stored entry is not a key";
}
[[nodiscard]] std::string describe(const app::NoFallbackDirectory& /*e*/) {
  return "no keychain backend, and no fallback directory";
}
template <class... Ts>
[[nodiscard]] std::string describe(const std::variant<Ts...>& error) {
  return std::visit([](const auto& e) { return describe(e); }, error);
}

constexpr std::string_view no_backend =
    "no keychain backend: the key went to the plain-text file";

// The steps' shared state: the store, its scratch fallback directory (used
// only if no backend answers, which fails the test anyway) and the verdict.
class KeychainCheck {
 public:
  explicit KeychainCheck(std::ostream& out)
      : out_{out},
        store_{app::SecretStoreOptions::for_service(
            QStringLiteral("io.github.zcobell.metoceanviewer.tests"),
            scratch_.isValid()
                ? std::optional{QFileInfo{scratch_.path()}.filesystemFilePath()}
                : std::nullopt)} {}

  [[nodiscard]] const app::SecretStore& store() const { return store_; }

  void ok(std::string_view step) { out_ << "ok   keychain " << step << '\n'; }

  /// Ends the test, once.
  void finish(bool passed, std::string_view step = {},
              const std::string& why = {}) {
    if (over_) {
      return;
    }
    over_ = true;
    if (not passed) {
      out_ << "FAIL keychain " << step << ": " << why << '\n';
    }
    out_ << (passed ? "self-test passed\n" : "self-test FAILED\n")
         << std::flush;
    // Queued: exit() does nothing before the event loop runs.
    QMetaObject::invokeMethod(
        QCoreApplication::instance(),
        [passed] {
          QCoreApplication::exit(passed ? EXIT_SUCCESS : EXIT_FAILURE);
        },
        Qt::QueuedConnection);
  }

 private:
  std::ostream& out_;
  QTemporaryDir scratch_;  // before store_, which is made from it
  app::SecretStore store_;
  bool over_ = false;
};

void remove_step(QObject& context,
                 const std::shared_ptr<KeychainCheck>& check) {
  check->store().remove_usgs_key().result.then(
      &context, [check](const app::SecretStore::Remove& removed) {
        if (not removed) {
          check->finish(false, "remove", describe(removed.error()));
          return;
        }
        check->ok("remove");
        check->finish(true);
      });
}

void read_step(QObject& context, const std::shared_ptr<KeychainCheck>& check) {
  check->store().read_usgs_key().result.then(
      &context, [&context, check](const app::SecretStore::UsgsKeyRead& read) {
        if (not read) {
          check->finish(false, "read", describe(read.error()));
          return;
        }
        if (read->storage != app::SecretStorage::keychain) {
          check->finish(false, "read", std::string{no_backend});
          return;
        }
        const bool same = read->value.transform([](const auto& key) {
          return key.reveal() == test_key;
        }) == std::optional{true};
        if (not same) {
          check->finish(false, "read", "it did not give back the key written");
          return;
        }
        check->ok("read");
        remove_step(context, check);
      });
}

}  // namespace

void start_keychain_self_test(QObject& context, std::ostream& out) {
  auto check = std::make_shared<KeychainCheck>(out);
  QTimer::singleShot(20s, &context, [check] {
    check->finish(false, "answers", "no answer within 20 s");
  });
  const auto key = providers::ApiKey::make(test_key);
  if (not key) {
    check->finish(false, "write", "the test key is not a key");
    return;
  }
  check->store().write_usgs_key(*key).result.then(
      &context, [&context, check](const app::SecretStore::Write& written) {
        if (not written) {
          check->finish(false, "write", describe(written.error()));
          return;
        }
        if (written->storage != app::SecretStorage::keychain) {
          check->finish(false, "write", std::string{no_backend});
          return;
        }
        check->ok("write");
        read_step(context, check);
      });
}

}  // namespace mov::ui
