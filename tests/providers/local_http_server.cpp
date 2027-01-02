// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "local_http_server.hpp"

#include <QByteArray>
#include <QHostAddress>
#include <QObject>
#include <QPointer>
#include <QTcpSocket>
#include <QTimer>
#include <QUrl>
#include <cstddef>
#include <memory>
#include <stdexcept>
#include <utility>

namespace mov::providers::test {

namespace {

/// One connection: the request read so far, then the reply being written.
struct Connection {
  QByteArray buffer;
  bool answered = false;
  bool complete = false;
};

[[nodiscard]] ReceivedRequest parse_request(const QByteArray& head) {
  ReceivedRequest r;
  const QList<QByteArray> lines = head.split('\n');
  const QList<QByteArray> first = lines.value(0).trimmed().split(' ');
  r.method = first.value(0);
  r.target = first.value(1);
  for (qsizetype i = 1; i < lines.size(); ++i) {
    const QByteArray line = lines[i].trimmed();
    const qsizetype colon = line.indexOf(':');
    if (colon > 0) {
      r.headers[line.left(colon).trimmed().toLower()] =
          line.mid(colon + 1).trimmed();
    }
  }
  return r;
}

[[nodiscard]] QByteArray head_of(const ServerReply& reply,
                                 qsizetype content_length) {
  QByteArray head = "HTTP/1.1 " + QByteArray::number(reply.status) + " X\r\n";
  bool has_length = false;
  for (const auto& [name, value] : reply.headers) {
    head += name + ": " + value + "\r\n";
    has_length = has_length or name.toLower() == "content-length";
  }
  if (not has_length) {
    head += "Content-Length: " + QByteArray::number(content_length) + "\r\n";
  }
  head += "Connection: close\r\n\r\n";
  return head;
}

}  // namespace

LocalHttpServer::LocalHttpServer(Handler handler, quint16 port)
    : handler_{std::move(handler)} {
  if (not server_.listen(QHostAddress::LocalHost, port)) {
    throw std::runtime_error("the local test server cannot listen");
  }
  QObject::connect(&server_, &QTcpServer::newConnection, this,
                   [this] { on_connection(); });
}

LocalHttpServer::~LocalHttpServer() = default;

quint16 LocalHttpServer::port() const { return server_.serverPort(); }

QUrl LocalHttpServer::url(const QByteArray& path) const {
  return QUrl::fromEncoded("http://127.0.0.1:" + QByteArray::number(port()) +
                           path);
}

void LocalHttpServer::on_connection() {
  while (QTcpSocket* socket = server_.nextPendingConnection()) {
    socket->setParent(this);
    auto state = std::make_shared<Connection>();
    QObject::connect(socket, &QTcpSocket::disconnected, this,
                     [this, socket, state] {
                       if (state->answered and not state->complete) {
                         ++dropped_;
                       }
                       socket->deleteLater();
                     });
    QObject::connect(
        socket, &QTcpSocket::readyRead, this, [this, socket, state] {
          state->buffer += socket->readAll();
          const qsizetype end = state->buffer.indexOf("\r\n\r\n");
          if (state->answered or end < 0) {
            return;
          }
          ReceivedRequest request = parse_request(state->buffer.left(end));
          const QByteArray sent = state->buffer.mid(end + 4);
          const auto length = request.headers.find("content-length");
          if (length != request.headers.end() and
              sent.size() < length->second.toLongLong()) {
            return;  // the rest of the body comes with a later call
          }
          request.body = sent;
          state->answered = true;
          requests_.push_back(request);
          const ServerReply reply = handler_(request);
          if (reply.silent) {
            return;
          }
          if (reply.hang_after_headers) {
            socket->write(head_of(reply, reply.body.size() + 1));
            socket->flush();
            return;
          }
          if (reply.chunks.empty()) {
            socket->write(head_of(reply, reply.body.size()));
            socket->write(reply.body);
            state->complete = true;
            socket->disconnectFromHost();
            return;
          }
          qsizetype total = 0;
          for (const QByteArray& c : reply.chunks) {
            total += c.size();
          }
          socket->write(head_of(reply, total));
          socket->flush();
          // One timer per piece, from the socket (which owns them).
          const QPointer<QTcpSocket> guard{socket};
          auto pieces = std::make_shared<std::vector<QByteArray>>(reply.chunks);
          auto next = std::make_shared<std::size_t>(0);
          // Its parent, the socket, deletes it.
          // NOLINTNEXTLINE(cppcoreguidelines-owning-memory)
          auto* timer = new QTimer(socket);
          timer->setInterval(reply.chunk_delay);
          QObject::connect(timer, &QTimer::timeout, socket,
                           [guard, pieces, next, timer, state] {
                             QTcpSocket* const s = guard.data();
                             if (s == nullptr) {
                               return;
                             }
                             if (*next < pieces->size()) {
                               s->write((*pieces)[(*next)++]);
                               s->flush();
                             }
                             if (*next == pieces->size()) {
                               timer->stop();
                               state->complete = true;
                               s->disconnectFromHost();
                             }
                           });
          timer->start();
        });
  }
}

}  // namespace mov::providers::test
