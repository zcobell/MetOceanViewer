// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/secret_words.hpp"

#include <QString>
#include <QStringView>
#include <variant>

#include "mov/app/secret_store.hpp"
#include "mov/core/overloaded.hpp"
#include "mov/io/error.hpp"
#include "mov/io/key_file.hpp"

namespace mov::app {

namespace {

// One visitor for the three error variants: each holds some of these.
template <class Error>
[[nodiscard]] QString failure(const Error& error, QStringView noun) {
  return std::visit(
      core::Overloaded{
          [](const KeychainRefused&) {
            return QStringLiteral("The keychain refused: it may be locked.");
          },
          [](const KeychainFailed&) {
            return QStringLiteral("The keychain failed; try again.");
          },
          [noun](const io::KeyFileError&) {
            return QStringLiteral("The %1 file could not be read.").arg(noun);
          },
          [noun](const io::FileError&) {
            return QStringLiteral("The %1 file could not be written.")
                .arg(noun);
          },
          [noun](const StoredSecretInvalid&) {
            return QStringLiteral("What is stored is not a %1.").arg(noun);
          },
          [](const NoFallbackDirectory&) {
            return QStringLiteral(
                "There is no keychain and no folder to keep it in.");
          }},
      error);
}

}  // namespace

QString secret_place(SecretStorage storage) {
  switch (storage) {
    case SecretStorage::keychain:
      return QStringLiteral("the system keychain");
    case SecretStorage::file:
      break;
  }
  return QStringLiteral(
      "a file only you can read (this system has no keychain)");
}

QString secret_failure(const SecretReadError& error, QStringView noun) {
  return failure(error, noun);
}

QString secret_failure(const SecretWriteError& error, QStringView noun) {
  return failure(error, noun);
}

QString secret_failure(const SecretRemoveError& error, QStringView noun) {
  return failure(error, noun);
}

}  // namespace mov::app
