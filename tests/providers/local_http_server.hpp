// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

// A scripted HTTP/1.1 server on loopback for the real transport's tests
// (docs/providers-design.md §10.3): plain HTTP, one request per connection,
// each answered by a handler: a status, headers, a body at once or in a
// drip, or headers and then silence. It records what it received and how
// many connections the client dropped before the reply was done.

#include <QByteArray>
#include <QObject>
#include <QTcpServer>
#include <QUrl>
#include <chrono>
#include <cstddef>
#include <functional>
#include <map>
#include <utility>
#include <vector>

namespace mov::providers::test {

struct ServerReply {
  int status = 200;
  std::vector<std::pair<QByteArray, QByteArray>> headers{};
  QByteArray body{};
  /// The body as these pieces, `chunk_delay` before each (a drip), when
  /// not empty.
  std::vector<QByteArray> chunks{};
  std::chrono::milliseconds chunk_delay{0};
  /// Send the headers, announce `body`'s length, then nothing.
  bool hang_after_headers = false;
  /// Send nothing at all: the connection stays open, silent.
  bool silent = false;
};

struct ReceivedRequest {
  QByteArray method;
  QByteArray target;
  /// Header names lower-cased.
  std::map<QByteArray, QByteArray> headers;
  /// The Content-Length bytes after them.
  QByteArray body{};
};

class LocalHttpServer final : public QObject {
 public:
  using Handler = std::function<ServerReply(const ReceivedRequest&)>;

  /// Listens on a free port of 127.0.0.1, or on `port` when given (a test
  /// that needs a port closed first, then open).
  explicit LocalHttpServer(Handler handler, quint16 port = 0);
  LocalHttpServer(const LocalHttpServer&) = delete;
  LocalHttpServer& operator=(const LocalHttpServer&) = delete;
  LocalHttpServer(LocalHttpServer&&) = delete;
  LocalHttpServer& operator=(LocalHttpServer&&) = delete;
  ~LocalHttpServer() override;

  [[nodiscard]] quint16 port() const;
  /// http://127.0.0.1:<port><path>
  [[nodiscard]] QUrl url(const QByteArray& path) const;

  [[nodiscard]] const std::vector<ReceivedRequest>& requests() const {
    return requests_;
  }
  /// Connections the client closed before the reply was complete.
  [[nodiscard]] std::size_t dropped() const { return dropped_; }

 private:
  void on_connection();

  Handler handler_;
  QTcpServer server_;
  std::vector<ReceivedRequest> requests_;
  std::size_t dropped_ = 0;
};

}  // namespace mov::providers::test
