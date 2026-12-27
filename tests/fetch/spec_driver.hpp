// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

// Runs a provider spec's fetch (OneStage or TwoStages) to its Finish in
// virtual time, answering each Send from a table of recorded bodies, each
// Parse with the spec's parse and each Merge with its merge: the pure tier
// of the provider tests (docs/providers-design.md §10.1). Timers fire at
// once (time jumps by the delay); an unanswered request is a refused
// connection, and is recorded so a test can name it.

#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <cstdint>
#include <deque>
#include <expected>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <tuple>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

#include "mov/core/overloaded.hpp"
#include "mov/core/time.hpp"
#include "mov/fetch/error.hpp"
#include "mov/fetch/retry.hpp"
#include "mov/fetch/spec/plan.hpp"
#include "mov/fetch/spec/wire.hpp"
#include "mov/fetch/steps.hpp"
#include "mov/io/wire/origin.hpp"
#include "mov/test/fixture.hpp"
#include "mov/test/must.hpp"
#include "mov/test/scratch_dir.hpp"

namespace mov::fetch::test {

/// A target as one string, unencoded: `base + path + ?name=value&...` for
/// a composed request, the link itself for a verbatim one.
[[nodiscard]] inline std::string url_of(const io::wire::Target& target) {
  return std::visit(
      core::Overloaded{[](const io::wire::Composed& c) {
                         std::string url{io::wire::base(c.origin)};
                         url += c.path;
                         char sep = '?';
                         for (const auto& p : c.query) {
                           url += sep;
                           url += p.name;
                           url += '=';
                           url += p.value;
                           sep = '&';
                         }
                         return url;
                       },
                       [](const io::wire::Verbatim& v) { return v.url(); }},
      target);
}

/// A recorded answer.
struct Canned {
  int status = 200;
  std::string body;
  std::string content_type = "application/json";
  std::string etag{};
};

/// The bytes of a fixture under tests/fixtures/.
[[nodiscard]] inline std::string fixture_text(std::string_view path) {
  return mov::test::read_bytes(mov::test::fixture(std::string{path}));
}

template <class Plan>
class SpecDriver {
 public:
  using Result = std::expected<Fetched<typename Plan::Value>, Failure>;
  using Answer = std::function<std::optional<Canned>(const WireRequest&)>;

  explicit SpecDriver(Answer answer) : answer_{std::move(answer)} {}

  /// Runs the fetch from `start` to its Finish.
  [[nodiscard]] Result run(typename Plan::Request request, Options options,
                           core::Time start) {
    now_ = start;
    auto started = Plan::start(std::move(request), options, now_);
    std::deque<typename Plan::Step> queue(
        std::make_move_iterator(started.steps.begin()),
        std::make_move_iterator(started.steps.end()));
    auto& machine = started.machine;
    std::optional<Result> result;
    // A step that asks for an event is answered by feeding it; the steps
    // the event causes join the queue.
    while (not queue.empty()) {
      auto step = std::move(queue.front());
      queue.pop_front();
      std::optional<typename Plan::Event> event = perform(step, result);
      if (event) {
        auto more = machine.on(std::move(*event), now_, Jitter::from_bits(0));
        for (auto& s : more) {
          queue.push_back(std::move(s));
        }
      }
    }
    return mov::test::must(std::move(result));
  }

  /// Every URL sent, in order (attempts included).
  [[nodiscard]] const std::vector<std::string>& sent() const { return sent_; }
  /// The URLs nothing answered.
  [[nodiscard]] const std::vector<std::string>& unanswered() const {
    return unanswered_;
  }

 private:
  using Specs = typename Plan::Specs;

  std::optional<typename Plan::Event> perform(typename Plan::Step& step,
                                              std::optional<Result>& result) {
    return std::visit(
        [&](auto& s) -> std::optional<typename Plan::Event> {
          return on_step(s, result);
        },
        step);
  }

  template <class T>
  std::optional<typename Plan::Event> on_step(Send<T>& send,
                                              std::optional<Result>& /*r*/) {
    using S = SpecByTarget<T, Specs>;
    const WireRequest wire = S::wire(send.target);
    const std::string url = url_of(wire.target);
    sent_.push_back(url);
    auto canned = answer_(wire);
    if (not canned) {
      unanswered_.push_back(url);
      return typename Plan::Event{event::Completed{
          .id = send.id, .outcome = TransportErrc::connection_refused}};
    }
    const std::uint64_t bytes{canned->body.size()};
    const int status = canned->status;
    bodies_[send.id.value] = *std::move(canned);
    return typename Plan::Event{event::Completed{
        .id = send.id, .outcome = Response{.status = status, .bytes = bytes}}};
  }

  template <class T>
  std::optional<typename Plan::Event> on_step(Parse<T>& parse,
                                              std::optional<Result>& /*r*/) {
    using S = SpecByTarget<T, Specs>;
    const Canned& canned = bodies_.at(parse.id.value);
    auto parsed = S::parse(parse.target,
                           Body{.text = canned.body,
                                .content_type = canned.content_type,
                                .etag = EntityTag::make(canned.etag),
                                .status = canned.status},
                           {});
    return typename Plan::Event{event::Parsed<typename S::Parsed>{
        .id = parse.id, .parsed = std::move(parsed)}};
  }

  template <class R, class P>
  std::optional<typename Plan::Event> on_step(Merge<R, P>& merge,
                                              std::optional<Result>& /*r*/) {
    using S = SpecByMerge<Merge<R, P>, Specs>;
    return typename Plan::Event{event::Merged<typename S::Value>{
        .value = S::merge(merge.request, std::move(merge.in_plan_order), {})}};
  }

  std::optional<typename Plan::Event> on_step(Wait& wait,
                                              std::optional<Result>& /*r*/) {
    now_ += wait.delay;
    return typename Plan::Event{event::WaitElapsed{.id = wait.id}};
  }

  template <class V>
  std::optional<typename Plan::Event> on_step(Finish<V>& finish,
                                              std::optional<Result>& result) {
    result = std::move(finish.result);
    return std::nullopt;
  }

  template <class Other>
  std::optional<typename Plan::Event> on_step(Other& /*step*/,
                                              std::optional<Result>& /*r*/) {
    return std::nullopt;  // CoolDown, Abort, Units
  }

  Answer answer_;
  core::Time now_{};
  std::map<std::uint32_t, Canned> bodies_;
  std::vector<std::string> sent_;
  std::vector<std::string> unanswered_;
};

/// An answer from a table of URL -> recorded answer.
template <class Plan>
[[nodiscard]] typename SpecDriver<Plan>::Answer table_answer(
    std::map<std::string, Canned> table) {
  return [table = std::move(table)](
             const WireRequest& wire) -> std::optional<Canned> {
    const auto it = table.find(url_of(wire.target));
    if (it == table.end()) {
      return std::nullopt;
    }
    return it->second;
  };
}

}  // namespace mov::fetch::test
