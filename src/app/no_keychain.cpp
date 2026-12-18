// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The keychain that does not exist (SecretStoreOptions::files_only).

#include <QObject>
#include <QString>
#include <memory>

#include "mov/app/detail/keychain.hpp"

namespace mov::app::detail {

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
  [[nodiscard]] static KeychainAnswer absent() {
    return KeychainAnswer{.status = KeychainStatus::unavailable,
                          .detail = "no keychain is used"};
  }
};

}  // namespace

std::unique_ptr<Keychain> make_no_keychain() {
  return std::make_unique<NoKeychain>();
}

}  // namespace mov::app::detail
