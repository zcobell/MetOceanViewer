// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

// Recorded exchanges for the FakeTransport (docs/providers-design.md §10.2):
// tests/fixtures/providers/cassettes/<name>/exchanges.json lists, in order,
// each request's URL (fully encoded, as the providers send it; no key) and
// its answer: status, the headers that matter, and the body file (a path
// under tests/fixtures/). A URL listed twice is answered in turn (a retry).
// A request the cassette does not hold is answered with a refused
// connection and recorded, so the test names it.

#include <QString>
#include <cstddef>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "mov/test/providers/fake_transport.hpp"

namespace mov::providers::test {

class Cassette {
 public:
  /// Loads tests/fixtures/providers/cassettes/<name>/exchanges.json; throws
  /// std::runtime_error when it is missing or malformed.
  [[nodiscard]] static Cassette load(const std::string& name);

  /// The script answering from this cassette (shares its state).
  [[nodiscard]] FakeTransport::Script script() const;

  /// Requests the cassette did not hold, in order.
  [[nodiscard]] std::vector<QString> unmatched() const;
  /// Exchanges never asked for.
  [[nodiscard]] std::size_t unused() const;

  /// Every cassette directory's name.
  [[nodiscard]] static std::vector<std::string> all();
  /// The exchanges.json text of a cassette, for the hygiene checks.
  [[nodiscard]] static std::string text(const std::string& name);

 private:
  struct State {
    std::map<QString, std::vector<FakeResponse>> answers;
    std::vector<QString> unmatched;
  };
  std::shared_ptr<State> state_ = std::make_shared<State>();
};

}  // namespace mov::providers::test
