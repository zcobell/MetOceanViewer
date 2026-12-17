// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/refresh_toasts.hpp"

#include <QString>
#include <chrono>
#include <optional>
#include <string_view>
#include <utility>
#include <variant>

#include "mov/app/message.hpp"
#include "mov/app/refresh_outcome.hpp"
#include "mov/app/to_message.hpp"
#include "mov/app/toast.hpp"
#include "mov/core/overloaded.hpp"

namespace mov::app {

namespace {

[[nodiscard]] std::optional<Toast> toast(Toast::Kind kind, Message message) {
  return Toast{
      .kind = kind, .message = std::move(message), .origin = std::nullopt};
}

/// refresh_stall_timeout in words: "2 minutes".
[[nodiscard]] QString stall_words() {
  using std::chrono::minutes;
  static_assert(refresh_stall_timeout % minutes{1} == refresh_stall_timeout.zero(),
                "the stall is told in whole minutes");
  const auto n = std::chrono::duration_cast<minutes>(refresh_stall_timeout).count();
  return n == 1 ? QStringLiteral("a minute")
                : QStringLiteral("%1 minutes").arg(n);
}

}  // namespace

std::optional<Toast> refresh_toast(std::string_view network,
                                   const RefreshOutcome& outcome) {
  const QString name =
      QString::fromUtf8(network.data(), static_cast<qsizetype>(network.size()));
  const QString not_updated =
      QStringLiteral("The %1 station list was not updated").arg(name);
  return std::visit(
      core::Overloaded{
          [&](const RefreshAccepted& a) {
            Message m{.title = QStringLiteral("The %1 station list was updated")
                                   .arg(name),
                      .body = QStringLiteral("It has %1 stations; it had %2.")
                                  .arg(static_cast<qulonglong>(a.stations))
                                  .arg(static_cast<qulonglong>(a.previous)),
                      .details = {}};
            if (not a.write_error) {
              return toast(Toast::Kind::success, std::move(m));
            }
            m.body += QStringLiteral(
                " It could not be saved, so the next start uses the old "
                "list.");
            m.details = to_message(*a.write_error).body;
            return toast(Toast::Kind::warning, std::move(m));
          },
          [&](const RefreshKept& k) {
            Message m = to_message(k.problem);
            m.title = not_updated;
            return toast(Toast::Kind::warning, std::move(m));
          },
          [](const RefreshCancelled&) { return std::optional<Toast>{}; },
          [&](const RefreshStalled&) {
            return toast(
                Toast::Kind::warning,
                Message{.title = not_updated,
                        .body = QStringLiteral(
                                    "Nothing arrived for %1, so the refresh "
                                    "was stopped. Try again later.")
                                    .arg(stall_words()),
                        .details = {}});
          },
          [&](const RefreshLayerFailed& f) {
            return toast(
                Toast::Kind::error,
                Message{.title = not_updated,
                        .body = QStringLiteral(
                                    "The new list was saved but could not be "
                                    "shown: %1 It is used from the next "
                                    "start.")
                                    .arg(thrown_sentence(f.thrown)),
                        .details = {}});
          }},
      outcome);
}

}  // namespace mov::app
