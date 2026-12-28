// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/test/providers/fake_transport.hpp"

#include <QPointer>
#include <QTimer>
#include <QUrl>
#include <algorithm>
#include <chrono>
#include <cstdint>
#include <memory>
#include <optional>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "mov/fetch/machine.hpp"
#include "mov/fetch/retry.hpp"
#include "mov/fetch/spec/wire.hpp"

namespace mov::test::providers {

using mov::providers::ExchangeControl;

namespace {

struct FakeState {
  QString url;
  QPointer<QObject> receiver;
  Completion completion;
  Transport::Done done;
  Transport::Received received;
  std::shared_ptr<FakeLog> log;
  bool over = false;
};

class FakeExchange final : public ExchangeControl {
 public:
  explicit FakeExchange(std::shared_ptr<FakeState> state)
      : state_{std::move(state)} {}
  FakeExchange(const FakeExchange&) = delete;
  FakeExchange& operator=(const FakeExchange&) = delete;
  FakeExchange(FakeExchange&&) = delete;
  FakeExchange& operator=(FakeExchange&&) = delete;
  ~FakeExchange() override = default;

  void abort() noexcept override {
    if (not state_->over) {
      state_->over = true;
      state_->done = nullptr;
      state_->received = nullptr;
      --state_->log->live;
      state_->log->events.push_back(
          {.kind = FakeLog::Kind::aborted, .url = state_->url});
    }
  }

 private:
  std::shared_ptr<FakeState> state_;
};

[[nodiscard]] Completion completion_of(const FakeResponse& response) {
  if (const auto* error = std::get_if<fetch::TransportErrc>(&response.what)) {
    return *error;
  }
  const auto& r = std::get<FakeAnswer>(response.what);
  const std::optional<std::string_view> date =
      r.date ? std::optional<std::string_view>{*r.date} : std::nullopt;
  return mov::providers::Answered{
      .response =
          fetch::Response{
              .status = r.status,
              .retry_after = r.retry_after
                                 ? fetch::retry_after(*r.retry_after, date)
                                 : std::nullopt,
              .rate_remaining = r.rate_remaining,
              .bytes = static_cast<std::uint64_t>(r.body.size())},
      .body = r.body,
      .content_type = r.content_type,
      .etag = fetch::EntityTag::make(std::string_view{
          r.etag.constData(), static_cast<std::size_t>(r.etag.size())})};
}

/// Delivers a completion, queued on the receiver, unless aborted first.
void deliver(const std::shared_ptr<FakeState>& state,
             std::chrono::milliseconds delay) {
  QObject* receiver = state->receiver.data();
  if (receiver == nullptr) {
    return;
  }
  QTimer::singleShot(delay, receiver, [weak = std::weak_ptr<FakeState>{state}] {
    const auto s = weak.lock();
    if (not s or s->over) {
      return;
    }
    s->over = true;
    --s->log->live;
    s->log->events.push_back({.kind = FakeLog::Kind::completed, .url = s->url});
    auto finish = std::move(s->done);
    finish(std::move(s->completion));
  });
}

/// The answer of an exchange that hung.
void answer(const std::shared_ptr<FakeState>& state,
            const FakeResponse& response) {
  state->completion = completion_of(response);
  const auto* const delay =
      std::get_if<std::chrono::milliseconds>(&response.when);
  deliver(state, delay != nullptr ? *delay : std::chrono::milliseconds{0});
}

}  // namespace

struct FakeTransport::Hanging {
  HttpRequest request;
  std::weak_ptr<FakeState> state;
};

std::size_t FakeLog::count(Kind k) const {
  return static_cast<std::size_t>(std::ranges::count_if(
      events, [k](const Entry& e) { return e.kind == k; }));
}

std::vector<QString> FakeLog::urls() const {
  std::vector<QString> out;
  out.reserve(requests.size());
  for (const HttpRequest& r : requests) {
    out.push_back(r.url.toString(QUrl::FullyEncoded));
  }
  return out;
}

FakeTransport::FakeTransport(Script script)
    : script_{std::move(script)}, log_{std::make_shared<FakeLog>()} {}

FakeTransport::~FakeTransport() {
  log_->events.push_back({.kind = FakeLog::Kind::destroyed, .url = {}});
}

Exchange FakeTransport::open(HttpRequest request, QObject* receiver, Done done,
                             Received received) {
  const QString url = request.url.toString(QUrl::FullyEncoded);
  const FakeResponse response = script_(request);
  log_->requests.push_back(request);
  log_->events.push_back({.kind = FakeLog::Kind::started, .url = url});
  ++log_->live;
  auto state = std::make_shared<FakeState>(
      FakeState{.url = url,
                .receiver = receiver,
                .completion = completion_of(response),
                .done = std::move(done),
                .received = std::move(received),
                .log = log_});
  if (const auto* delay =
          std::get_if<std::chrono::milliseconds>(&response.when)) {
    deliver(state, *delay);
  } else {
    hanging_.push_back(Hanging{.request = std::move(request), .state = state});
  }
  return Exchange{std::make_unique<FakeExchange>(std::move(state))};
}

bool FakeTransport::complete(const QString& url_part,
                             const FakeResponse& response) {
  for (auto it = hanging_.begin(); it != hanging_.end(); ++it) {
    const auto state = it->state.lock();
    if (state and not state->over and state->url.contains(url_part)) {
      hanging_.erase(it);
      answer(state, response);
      return true;
    }
  }
  return false;
}

bool FakeTransport::complete_all(const Script& script) {
  const bool any = hanging() > 0;
  const std::vector<Hanging> waiting = std::exchange(hanging_, {});
  std::ranges::for_each(waiting, [&script](const Hanging& h) {
    if (const auto state = h.state.lock(); state and not state->over) {
      answer(state, script(h.request));
    }
  });
  return any;
}

bool FakeTransport::receive(const QString& url_part, std::uint64_t bytes) {
  for (const Hanging& h : hanging_) {
    const auto state = h.state.lock();
    if (state and not state->over and state->url.contains(url_part)) {
      QObject* receiver = state->receiver.data();
      if (receiver != nullptr) {
        QMetaObject::invokeMethod(
            receiver,
            [weak = std::weak_ptr<FakeState>{state}, bytes] {
              const auto s = weak.lock();
              if (s and not s->over and s->received) {
                s->received(bytes);
              }
            },
            Qt::QueuedConnection);
      }
      return true;
    }
  }
  return false;
}

std::size_t FakeTransport::hanging() const {
  return static_cast<std::size_t>(
      std::ranges::count_if(hanging_, [](const Hanging& h) {
        const auto state = h.state.lock();
        return state and not state->over;
      }));
}

}  // namespace mov::test::providers
