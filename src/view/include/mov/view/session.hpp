// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <array>
#include <chrono>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <variant>
#include <vector>

#include "mov/core/hwm_stats.hpp"
#include "mov/core/provider/coops.hpp"
#include "mov/core/provider/query.hpp"
#include "mov/core/shared.hpp"
#include "mov/core/station.hpp"
#include "mov/core/station_table.hpp"
#include "mov/core/time.hpp"
#include "mov/core/units.hpp"
#include "mov/io/file_type.hpp"
#include "mov/io/read.hpp"
#include "mov/io/session.hpp"
#include "mov/view/camera_position.hpp"
#include "mov/view/compare.hpp"
#include "mov/view/compare_slot.hpp"
#include "mov/view/hwm_content.hpp"
#include "mov/view/hwm_plot.hpp"
#include "mov/view/hwm_ref.hpp"
#include "mov/view/layer_id.hpp"
#include "mov/view/pairing.hpp"
#include "mov/view/pairing_tolerance.hpp"
#include "mov/view/query_state.hpp"
#include "mov/view/saved_answer.hpp"
#include "mov/view/station_settings.hpp"
#include "mov/view/type_states.hpp"

/// What a session saves of the application, in the application's own types, and
/// as a file has it (mov/io/session.hpp). Taking it copies no data: tables,
/// marks and answers are shared.
namespace mov::view {

// ---- The work: what the user made -------------------------------------------

struct MarksSettings {
  core::ErrorClasses classes;
  HwmPlotSettings plot;
  friend bool operator==(const MarksSettings&, const MarksSettings&) = default;
};

/// A project layer, without its data: two of one id are of the same. So what
/// was saved can be kept to compare with, and keeps no data that the user has
/// removed since.
struct LayerWork {
  LayerId id;
  std::string name;
  /// The name of the file it came from, without its folder.
  std::string source;
  bool shown;
  std::variant<StationSettings, MarksSettings> settings;
  friend bool operator==(const LayerWork&, const LayerWork&) = default;
};

/// What the user has a say in, of what runs are compared with.
struct PairingWork {
  /// This session's own; nullopt while it follows the settings.
  std::optional<PairingTolerance> tolerance{};
  ManualPairs manual{};
  RunsAgainstTide against_tide{};
  friend bool operator==(const PairingWork&, const PairingWork&) = default;
};

struct ComparedWork {
  SavedChoice choice;
  /// Its line is drawn.
  bool shown;
  friend bool operator==(const ComparedWork&, const ComparedWork&) = default;
};

struct CompareWork {
  /// As it was asked for. The instants that it was are no work of the user's:
  /// SessionLook::compared_at.
  core::QueryRange range;
  Measure measure;
  /// By CompareSlot::index; at least one.
  std::array<std::optional<ComparedWork>, CompareSlot::count> members{};
  friend bool operator==(const CompareWork&, const CompareWork&) = default;
};

/// What the user has made. A session is changed when its work is not equal to
/// the work that was saved: the compiler compares every member, so none is
/// forgotten.
struct SessionWork {
  /// In the order of the list.
  std::vector<LayerWork> layers{};
  TypeStates types{};
  PairingWork pairing{};
  std::optional<CompareWork> compare{};
  friend bool operator==(const SessionWork&, const SessionWork&) = default;
};

/// Whether anything would be lost with `work`: a layer or a compared station.
/// Without either, the rest is a setting of nothing.
[[nodiscard]] bool is_worth_keeping(const SessionWork& work) noexcept;

// ---- The look, and all of it ------------------------------------------------

/// Where the user was looking: saved, and no change of the session.
struct SessionLook {
  CameraPosition camera = home_camera();
  /// Details'.
  core::QueryRange range = default_range;
  std::optional<std::variant<SavedChoice, HwmRef>> selected{};
  /// The part of the time axis that Details' chart shows; nullopt for all of
  /// it.
  std::optional<core::TimeRange> window{};
  /// The instants that Compare's range was; nullopt while nothing was asked
  /// over it.
  std::optional<core::TimeRange> compared_at{};
  /// One that is taken.
  std::optional<CompareSlot> highlighted{};
  std::optional<core::coops::Datum> picked_datum{};
  bool comparing = false;
  friend bool operator==(const SessionLook&, const SessionLook&) = default;
};

/// What a file of stations holds, as it was read.
struct StationsData {
  /// What the file was; nullopt for one of a session that did not say, or that
  /// named a kind this version does not know.
  std::optional<io::FileType> kind;
  core::Shared<core::StationTable> table;
  friend bool operator==(const StationsData&, const StationsData&) = default;
};
/// A layer's data, stations or marks as its LayerWork::settings are.
using LayerData = std::variant<StationsData, core::Shared<HwmContent>>;

struct SessionState {
  SessionWork work{};
  /// Of each of work.layers, in their order.
  std::vector<LayerData> data{};
  SessionLook look{};
  /// What the networks answered, of what is shown. None is null.
  std::vector<std::shared_ptr<const SavedAnswer>> answers{};
};
/// Of equal answers, whether they are shared or not.
[[nodiscard]] bool operator==(const SessionState& a, const SessionState& b);

/// What a file says of itself, for information: nothing that is read depends on
/// it.
struct SessionImprint {
  core::StationText application;
  std::chrono::sys_seconds saved;
  io::SessionDisplay display;
};

// ---- To a file and back -----------------------------------------------------

/// `state` as a file holds it. What the application allows and the format does
/// not is made to fit, so that no Save is refused for it:
/// - a name is cut at session_limits::string_bytes, and what is no text in it
///   replaced; in the name of a file so is a `/` and a `\`;
/// - a pair by hand is left out when either station's layer is gone, or the
///   partner's is a run's; so is a run against the tide that is none any more;
/// - a comparison without a station is none.
/// io::check_session says what is left to refuse: too much data.
[[nodiscard]] io::SessionFile to_file(const SessionState& state,
                                      const SessionImprint& imprint);

/// The longest range that is taken from a file although the file has no answer
/// over it. The networks would be asked for it as soon as the session is open,
/// by nobody's wish: a year is some ten requests, and a thousand years ten
/// thousand.
inline constexpr std::chrono::days max_unanswered_range{366};

/// `file` in the application's types, its layers with the ids `fresh`, in their
/// order. The warnings say what this version shows otherwise than the file has
/// it, so that saving over the file would lose it.
/// Precondition: an id for each layer.
[[nodiscard]] io::Read<SessionState> from_file(const io::SessionFile& file,
                                               std::span<const LayerId> fresh);

}  // namespace mov::view
