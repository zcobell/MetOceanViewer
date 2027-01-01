// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <array>
#include <chrono>
#include <expected>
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
#include "mov/io/error.hpp"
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
  /// CompareLook::at.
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

/// How the user looked at the compared stations.
struct CompareLook {
  /// The instants that CompareWork::range was; nullopt while nothing was asked
  /// over it.
  std::optional<core::TimeRange> at{};
  /// One that is taken.
  std::optional<CompareSlot> highlighted{};
  /// They are what is shown.
  bool comparing = false;
  friend bool operator==(const CompareLook&, const CompareLook&) = default;
};

/// Where the user was looking: saved, and no change of the session.
struct SessionLook {
  CameraPosition camera = home_camera();
  /// Details'.
  core::QueryRange range = default_range;
  std::optional<std::variant<SavedChoice, HwmRef>> selected{};
  /// The part of the time axis that Details' chart shows; nullopt for all of
  /// it.
  std::optional<core::TimeRange> window{};
  /// Nothing without a comparison.
  std::optional<CompareLook> compare{};
  std::optional<core::coops::Datum> picked_datum{};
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

struct StationsLayer {
  StationSettings set;
  StationsData data;
  friend bool operator==(const StationsLayer&, const StationsLayer&) = default;
};
struct MarksLayer {
  MarksSettings set;
  core::Shared<HwmContent> data;
  friend bool operator==(const MarksLayer&, const MarksLayer&) = default;
};
/// A project layer with its data.
struct LayerState {
  LayerId id;
  std::string name;
  /// LayerWork::source.
  std::string source;
  bool shown;
  std::variant<StationsLayer, MarksLayer> content;
  friend bool operator==(const LayerState&, const LayerState&) = default;
};

/// What a network answered. Two are equal when the answers are, shared or not.
using KeptAnswer = core::Shared<SavedAnswer>;

/// All that a session is: its work (work_of), with the data, and the look.
struct SessionState {
  /// In the order of the list.
  std::vector<LayerState> layers{};
  TypeStates types{};
  PairingWork pairing{};
  std::optional<CompareWork> compare{};
  SessionLook look{};
  /// Of what is shown.
  std::vector<KeptAnswer> answers{};
  friend bool operator==(const SessionState&, const SessionState&) = default;
};

[[nodiscard]] LayerWork work_of(const LayerState& layer);
[[nodiscard]] SessionWork work_of(const SessionState& state);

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
/// - a comparison without a station is none;
/// - of a look, what is of a layer or a station that is not there, and instants
///   that the compared range cannot have been.
///
/// Two laws, for each `state` whose layers have ids of their own:
/// - made to fit once, it fits: to_file(from_file(to_file(state)).value) is
///   to_file(state);
/// - io::check_session takes it, or says over_limit: too much data.
[[nodiscard]] io::SessionFile to_file(const SessionState& state,
                                      const SessionImprint& imprint);

/// What `layer` takes of what a session has room for, or why no session can
/// hold it. Linear in its data.
[[nodiscard]] std::expected<io::SessionShare, io::FormatError> share_of(
    const LayerState& layer);

/// Ids for the layers of any file: it has no more than so many.
using LayerIds = std::span<const LayerId, io::session_limits::layers>;

/// `file` in the application's types, its layers with the first ids of `fresh`,
/// in their order. The warnings say what this version shows otherwise than the
/// file has it, so that saving over the file would lose it: without one,
/// to_file() makes the same file again, but for a zoom that no map has, which
/// is the nearest that one has, and a Details range that is not there, which is
/// the usual one. Precondition: io::check_session takes `file`, as it does all
/// that io::read_session gives.
[[nodiscard]] io::Read<SessionState> from_file(const io::SessionFile& file,
                                               LayerIds fresh);

}  // namespace mov::view
