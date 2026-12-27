// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

// Every Qt message of the process while it lives (qInstallMessageHandler),
// from any thread: the tests that no secret reaches a log
// (docs/providers-design.md §8). One at a time. Qt tests only.

#include <QString>
#include <QtGlobal>
#include <algorithm>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

namespace mov::test {

class MessageCapture {
 public:
  MessageCapture() : previous_{qInstallMessageHandler(&capture)} {
    const std::lock_guard lock{state().mutex};
    state().messages.clear();
  }
  MessageCapture(const MessageCapture&) = delete;
  MessageCapture& operator=(const MessageCapture&) = delete;
  MessageCapture(MessageCapture&&) = delete;
  MessageCapture& operator=(MessageCapture&&) = delete;
  ~MessageCapture() { qInstallMessageHandler(previous_); }

  /// The messages so far.
  // The log is one for the process, but only a capture may be asked for it.
  // NOLINTNEXTLINE(readability-convert-member-functions-to-static)
  [[nodiscard]] std::vector<std::string> messages() const {
    const std::lock_guard lock{state().mutex};
    return state().messages;
  }
  /// Whether any message so far contains `text`.
  // NOLINTNEXTLINE(readability-convert-member-functions-to-static)
  [[nodiscard]] bool any_contains(std::string_view text) const {
    const std::lock_guard lock{state().mutex};
    return std::ranges::any_of(state().messages, [text](const std::string& m) {
      return m.find(text) != std::string::npos;
    });
  }

 private:
  struct State {
    std::mutex mutex;
    std::vector<std::string> messages;
  };
  static State& state() {
    static State instance;
    return instance;
  }
  static void capture(QtMsgType /*type*/, const QMessageLogContext& /*where*/,
                      const QString& message) {
    const std::lock_guard lock{state().mutex};
    state().messages.push_back(message.toStdString());
  }

  QtMessageHandler previous_;
};

}  // namespace mov::test
