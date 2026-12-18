// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// `--record-cassette DIR` (docs/providers-design.md section 10.2): a
// transport that passes every request to the real one and keeps what came
// back, to be saved as a FakeTransport cassette for the tests. It records
// no key: a request that carries one, or a URL that names one, is refused
// before it is sent, and the saved text is checked once more, as
// tools/record_cassette.py does.

#pragma once

#include <QByteArray>
#include <QObject>
#include <QString>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

#include "mov/core/stop_token.hpp"
#include "mov/io/error.hpp"
#include "mov/providers/transport.hpp"

namespace mov::cli::qt {

/// One exchange as the cassette keeps it.
struct RecordedExchange {
  QString url;
  int status{0};
  QByteArray content_type{};
  QByteArray etag{};
  std::optional<std::int64_t> retry_after_seconds{};
  QByteArray body{};
};

/// What the recording saw, shared by the transport and the runner (both on
/// the network's thread; the cassette is saved from a copy).
struct Recording {
  std::vector<RecordedExchange> exchanges;
  /// A request refused because it carried a key or was not https: nothing
  /// is saved.
  bool refused_key{false};
  /// Set when the run ends: what completes later is not recorded.
  bool closed{false};
};

/// Whether `text` names an API key (`api-key`, `api_key`, `apikey`, any
/// case), as tools/record_cassette.py's KEY_PATTERN.
[[nodiscard]] bool names_api_key(std::string_view text) noexcept;

class RecordingTransport final : public providers::Transport {
 public:
  RecordingTransport(std::unique_ptr<providers::Transport> inner,
                     std::shared_ptr<Recording> recording);
  RecordingTransport(const RecordingTransport&) = delete;
  RecordingTransport& operator=(const RecordingTransport&) = delete;
  RecordingTransport(RecordingTransport&&) = delete;
  RecordingTransport& operator=(RecordingTransport&&) = delete;
  ~RecordingTransport() override;

 private:
  /// A request with a key, whose URL names one, or that is not https, is
  /// never sent: it completes (queued) with TransportErrc::other, which
  /// the fetch layer does not retry, and marks the recording refused.
  [[nodiscard]] providers::Exchange open(providers::HttpRequest request,
                                         QObject* receiver, Done done,
                                         Received received) override;

  std::unique_ptr<providers::Transport> inner_;
  std::shared_ptr<Recording> recording_;
};

/// Why a recording was not saved.
enum class SaveErrc : std::uint8_t {
  /// A request carried a key, or the text names one.
  names_key,
  /// The directory's name is not a cassette name (`[a-z0-9_]+`).
  bad_name,
};
using SaveError = std::variant<SaveErrc, io::Error>;

/// Writes `dir`/bodyN-<hash>.json|txt (the hash, FNV-1a of the bytes, so
/// no body of an earlier recording is overwritten with other bytes) and
/// then `dir`/exchanges.json, each atomically, then removes the body files
/// of an earlier recording there that the new one does not have: the
/// format tests/support/providers/cassette.cpp reads. The bodies are named
/// `providers/cassettes/<dir's name>/<file>`
/// (the fixture path the test resolves, so `dir` belongs in
/// tests/fixtures/providers/cassettes/). `stop` is checked before each
/// file; a stop is io::Cancelled, with exchanges.json not yet replaced.
/// Blocking I/O: on a worker.
[[nodiscard]] std::expected<void, SaveError> save_cassette(
    const std::filesystem::path& dir, const Recording& recording,
    const core::StopToken& stop);

}  // namespace mov::cli::qt
