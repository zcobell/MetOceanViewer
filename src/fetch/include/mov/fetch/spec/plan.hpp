// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

// A fetch as the job runs it (docs/providers-design.md §6.3): one stage
// (Machine<S>) or two (Then<S1, Bind, S2>), and which of its specs answers
// a step. A step names its stage by type alone (Then's static_assert: the
// stages' targets, parts and values are distinct), so the spec that parses
// a Parse<T> is the one whose Target is T, and the one that merges a
// Merge<R, P> the one whose Request is R and Part is P.

#include <tuple>
#include <type_traits>
#include <utility>

#include "mov/core/time.hpp"
#include "mov/fetch/machine.hpp"
#include "mov/fetch/spec/wire.hpp"
#include "mov/fetch/steps.hpp"
#include "mov/fetch/then.hpp"

namespace mov::fetch {

/// A fetch of one stage.
template <WireSpec S>
struct OneStage {
  using Machine = fetch::Machine<S>;
  using Request = typename S::Request;
  using Value = typename S::Value;
  using Event = fetch::Event<S>;
  using Step = fetch::Step<S>;
  using Specs = std::tuple<S>;

  [[nodiscard]] static auto start(Request request, Options options,
                                  core::Time now) {
    return Machine::start(std::move(request), options, now);
  }
};

/// A fetch of two stages, stage 1's value bound into stage 2's request.
template <WireSpec S1, class Bind, WireSpec S2>
  requires StageBind<Bind, S1, S2>
struct TwoStages {
  using Machine = Then<S1, Bind, S2>;
  using Request = typename S1::Request;
  using Value = typename S2::Value;
  using Event = typename Machine::Event;
  using Step = typename Machine::Step;
  using Specs = std::tuple<S1, S2>;

  [[nodiscard]] static auto start(Request request, Options options,
                                  core::Time now) {
    return Machine::start(std::move(request), options, now);
  }
};

namespace detail {

template <class T, class Tuple>
struct SpecByTarget;
template <class T, class S, class... Rest>
struct SpecByTarget<T, std::tuple<S, Rest...>>
    : std::conditional_t<std::is_same_v<typename S::Target, T>,
                         std::type_identity<S>,
                         SpecByTarget<T, std::tuple<Rest...>>> {};

template <class M, class Tuple>
struct SpecByMerge;
template <class M, class S, class... Rest>
struct SpecByMerge<M, std::tuple<S, Rest...>>
    : std::conditional_t<
          std::is_same_v<Merge<typename S::Request, typename S::Part>, M>,
          std::type_identity<S>, SpecByMerge<M, std::tuple<Rest...>>> {};

}  // namespace detail

/// The spec of `Specs` (a std::tuple) whose Target is T.
template <class T, class Specs>
using SpecByTarget = typename detail::SpecByTarget<T, Specs>::type;

/// The spec of `Specs` whose Merge step is M (its request and part).
template <class M, class Specs>
using SpecByMerge = typename detail::SpecByMerge<M, Specs>::type;

}  // namespace mov::fetch
