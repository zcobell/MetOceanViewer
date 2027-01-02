// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <array>
#include <chrono>
#include <compare>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include "mov/core/datum.hpp"
#include "mov/core/geo.hpp"
#include "mov/core/hwm.hpp"
#include "mov/core/hwm_stats.hpp"
#include "mov/core/provider/coops.hpp"
#include "mov/core/provider/query.hpp"
#include "mov/core/provider/usgs.hpp"
#include "mov/core/quantity.hpp"
#include "mov/core/series_settings.hpp"
#include "mov/core/shared.hpp"
#include "mov/core/station.hpp"
#include "mov/core/station_table.hpp"
#include "mov/core/time.hpp"
#include "mov/core/timeseries.hpp"
#include "mov/core/unit_system.hpp"
#include "mov/core/units.hpp"
#include "mov/io/error.hpp"
#include "mov/io/file_type.hpp"
#include "mov/io/line_style.hpp"
#include "mov/io/read.hpp"
#include "mov/io/read_limits.hpp"

/// Sessions: `.movs` files (docs/session-format.md, docs/phase6-design.md
/// section 6). The types here are the file's contents as plain values: what
/// the application makes of them (its layer ids, its menus) is not known here.
///
/// A layer owns its data and an answer its series; layers and stations are
/// named by their place. What a file of the format cannot hold, check_session
/// refuses. Two laws hold:
///
///   - whatever a reader gives can be written: check_session holds for it;
///   - where check_session(s) holds, parse_session(format_session(s)) is `s`,
///     without a warning, and write_session fails for the disk or a stop only.
namespace mov::io {

inline constexpr unsigned session_major = 1;
/// 1.1 has the national datums. A file is written with the lowest minor that
/// has all it uses.
inline constexpr unsigned session_minor = 1;

/// What a session may hold (docs/session-format.md, "Limits"). The reader and
/// the writer keep the same ones, so what is saved can be opened.
namespace session_limits {

/// Line 1, line 2 and every other line, each with its line end, and all of
/// them. Line 1 is found by detect_file in the first 64 KiB of the file.
inline constexpr std::size_t first_line_bytes = std::size_t{4} << 10;
inline constexpr std::size_t header_line_bytes = std::size_t{16} << 20;
inline constexpr std::size_t line_bytes = std::size_t{128} << 20;
inline constexpr std::uint64_t text_bytes = std::uint64_t{4} << 30;
/// What the data take in memory (session_load), with the text of the `answer`
/// lines.
inline constexpr std::uint64_t memory_bytes = std::uint64_t{1} << 30;

inline constexpr std::size_t layers = 1000;
/// Of one layer.
inline constexpr std::size_t stations = std::size_t{1} << 17;
/// Of one layer, and of one answer.
inline constexpr std::size_t columns = 64;
inline constexpr std::size_t values = std::size_t{1} << 22;
inline constexpr std::size_t axis_runs = std::size_t{1} << 20;
inline constexpr std::size_t marks = 1'000'000;
inline constexpr std::size_t answers = 1000;
inline constexpr std::size_t manual_pairs = 100'000;
inline constexpr std::size_t shown_types = 1024;
/// Meters from a station to its partner, when one is looked for.
inline constexpr std::int32_t tolerance = 10'000;
inline constexpr std::size_t site_series = 4096;
/// A name, a label or any other text.
inline constexpr std::size_t string_bytes = std::size_t{4} << 10;
/// Any time shift, either way: that of core::max_abs_time_ms.
inline constexpr std::chrono::milliseconds time_shift{core::max_abs_time_ms};

}  // namespace session_limits

// ---- stations ------------------------------------------------------------

/// A layer of a session: its place in SessionWork::layers.
class LayerIndex {
 public:
  constexpr LayerIndex() noexcept = default;
  explicit constexpr LayerIndex(std::size_t l) noexcept : l_{l} {}
  [[nodiscard]] constexpr std::size_t value() const noexcept { return l_; }
  friend constexpr auto operator<=>(LayerIndex, LayerIndex) = default;

 private:
  std::size_t l_{};
};

/// A station of a layer, by its place in the layer's table.
struct LayerStation {
  LayerIndex layer;
  core::StationIndex station;
  friend constexpr auto operator<=>(const LayerStation&,
                                    const LayerStation&) = default;
};

/// A station as itself, without what is asked of it.
using SessionStation =
    std::variant<core::StationId<core::provider::Coops>,
                 core::StationId<core::provider::Usgs>,
                 core::StationId<core::provider::Ndbc>, LayerStation>;

/// Who picked the datum.
enum class DatumPickedBy : std::uint8_t {
  by_default,
  /// A model run that the station is compared with (decision 133).
  follows_run,
  user,
};

struct CoopsPick {
  core::coops::ProductChoice product;
  /// Kept also while the product has none.
  core::coops::Datum datum;
  DatumPickedBy datum_by;
  friend bool operator==(const CoopsPick&, const CoopsPick&) = default;
};
/// A CO-OPS station and what is picked of it; no pick for one that never had
/// menus to pick from.
struct CoopsStation {
  core::StationId<core::provider::Coops> id;
  std::optional<CoopsPick> pick{};
  friend bool operator==(const CoopsStation&, const CoopsStation&) = default;
};

struct UsgsPick {
  core::usgs::ByParameter series;
  /// Not written while it is the site's own datum.
  DatumPickedBy datum_by = DatumPickedBy::by_default;
  friend bool operator==(const UsgsPick&, const UsgsPick&) = default;
};
/// A USGS site; no pick while its series are not known.
struct UsgsStation {
  core::StationId<core::provider::Usgs> id;
  std::optional<UsgsPick> pick{};
  friend bool operator==(const UsgsStation&, const UsgsStation&) = default;
};

/// An NDBC station and the column shown.
struct NdbcStation {
  core::StationId<core::provider::Ndbc> id;
  std::optional<core::Quantity> column{};
  friend bool operator==(const NdbcStation&, const NdbcStation&) = default;
};

/// A network's station with what is asked of it: one alternative a network
/// (docs/adding-a-network.md).
using NetworkChoice = std::variant<CoopsStation, UsgsStation, NdbcStation>;
/// The same, or a station of a layer, of which nothing is asked.
using StationPick =
    std::variant<CoopsStation, UsgsStation, NdbcStation, LayerStation>;

/// The station alone, whatever is asked of it.
[[nodiscard]] SessionStation station_of(const StationPick& pick);

// ---- layers --------------------------------------------------------------

enum class SessionRole : std::uint8_t { model, observations };

/// A color of the application's palette, by its place there. That there is one
/// is for the application to check.
struct PaletteColor {
  std::uint8_t slot;
  friend constexpr bool operator==(PaletteColor, PaletteColor) = default;
};
struct RgbColor {
  std::uint8_t red;
  std::uint8_t green;
  std::uint8_t blue;
  friend constexpr bool operator==(RgbColor, RgbColor) = default;
};
using SessionColor = std::variant<PaletteColor, RgbColor>;

struct SessionStations {
  /// What the file was that it came from: a kind of station file. For
  /// information; nullopt for one that this version does not know.
  std::optional<FileType> kind{};
  SessionRole role;
  SessionColor color;
  /// A file without one says solid.
  LineStyle line = LineStyle::solid;
  /// What the user states of the series, and how they are moved. They are made
  /// for `table`: check_session refuses those of another.
  core::SeriesSettings settings;
  /// As the file had them, without the settings; it has a column at least.
  core::Shared<core::StationTable> table;
  friend bool operator==(const SessionStations&,
                         const SessionStations&) = default;
};

struct SessionMarks {
  /// The unit of the heights in the file they came from, as the user said it.
  core::MarkUnit unit;
  core::ErrorClasses classes;
  core::Intercept intercept;
  std::optional<core::MarkBand> band{};
  core::Shared<std::vector<core::HighWaterMark>> marks;
  friend bool operator==(const SessionMarks&, const SessionMarks&) = default;
};

struct SessionLayer {
  core::StationText name;
  /// The name of the file it came from, without its folder: a `/` or `\` is
  /// refused.
  core::StationText source;
  bool shown;
  std::variant<SessionStations, SessionMarks> data;
  friend bool operator==(const SessionLayer&, const SessionLayer&) = default;
};

// ---- the work ------------------------------------------------------------

/// The user's own pair of a station of a run; nullopt for "None". A partner is
/// what was observed: never the station itself, nor one of another run.
using ManualPairs = std::map<LayerStation, std::optional<SessionStation>>;

struct SessionPairing {
  /// How far a partner may be that is looked for, in meters: 1 to
  /// session_limits::tolerance. nullopt while the session follows the
  /// application's setting.
  std::optional<std::int32_t> tolerance{};
  ManualPairs manual{};
  /// The runs whose water level is compared with the predicted tide, and not
  /// with a measured one: layers whose role is `model`.
  std::set<LayerIndex> against_tide{};
  friend bool operator==(const SessionPairing&,
                         const SessionPairing&) = default;
};

/// What Compare draws of each station.
enum class SeriesMeasure : std::uint8_t { observed, predicted, residual };
/// The run of a layer, and the run less the observations.
struct ModelMeasure {
  LayerIndex layer;
  friend constexpr bool operator==(ModelMeasure, ModelMeasure) = default;
};
struct ModelMinusObserved {
  LayerIndex layer;
  friend constexpr bool operator==(ModelMinusObserved,
                                   ModelMinusObserved) = default;
};
using SessionMeasure =
    std::variant<SeriesMeasure, ModelMeasure, ModelMinusObserved>;

struct ComparedStation {
  StationPick station;
  /// Its line is drawn.
  bool shown;
  friend bool operator==(const ComparedStation&,
                         const ComparedStation&) = default;
};

struct SessionCompare {
  /// The places A to F: a station keeps its place.
  static constexpr std::size_t slots = 6;

  /// As it was asked for. The instants that it was are no work of the user's:
  /// CompareLook::at.
  core::QueryRange range;
  SessionMeasure measure;
  /// At least one, and no station twice: with none there is no SessionCompare.
  std::array<std::optional<ComparedStation>, slots> members{};
  friend bool operator==(const SessionCompare&,
                         const SessionCompare&) = default;
};

/// What the user has made: a change of it is a change of the session.
struct SessionWork {
  /// In the order of the application's list.
  std::vector<SessionLayer> layers{};
  /// The station types that were switched, by token; a token that this version
  /// does not know is kept.
  std::map<std::string, bool, std::less<>> types{};
  SessionPairing pairing{};
  std::optional<SessionCompare> compare{};
  friend bool operator==(const SessionWork&, const SessionWork&) = default;
};

// ---- the view ------------------------------------------------------------

struct SessionCamera {
  core::Location center;
  double zoom;
  friend bool operator==(const SessionCamera&, const SessionCamera&) = default;
};

/// A mark of a layer, by their places.
struct LayerMark {
  LayerIndex layer;
  std::size_t mark;
  friend constexpr bool operator==(const LayerMark&,
                                   const LayerMark&) = default;
};

/// How the user looked at the compared stations.
struct CompareLook {
  /// The instants that SessionCompare::range was; nullopt while nothing was
  /// asked over it.
  std::optional<core::TimeRange> at{};
  /// The place of the highlighted station: one that is taken.
  std::optional<std::size_t> highlighted{};
  /// They are what is shown.
  bool comparing;
  friend bool operator==(const CompareLook&, const CompareLook&) = default;
};

/// Where the user was looking: saved, and no change of the session.
struct SessionView {
  SessionCamera camera;
  /// The Details panel's; nullopt for one that this version does not know.
  std::optional<core::QueryRange> range{};
  std::optional<std::variant<StationPick, LayerMark>> selected{};
  /// The part of the time axis that the chart shows; nullopt for all of it.
  std::optional<core::TimeRange> window{};
  /// Something exactly when SessionWork::compare is.
  std::optional<CompareLook> compare{};
  /// The datum that the user last picked of a CO-OPS station, for the next one;
  /// nullopt while none was, and for one that this version does not know.
  std::optional<core::coops::Datum> picked_datum{};
  friend bool operator==(const SessionView&, const SessionView&) = default;
};

// ---- saved answers -------------------------------------------------------

enum class AnswerRole : std::uint8_t { observed, predicted, other };

struct AnswerSeries {
  AnswerRole role;
  core::Shared<core::TimeSeries> series;
  friend bool operator==(const AnswerSeries&, const AnswerSeries&) = default;
};

/// Whose answer it is, with what was asked: one alternative a network
/// (docs/adding-a-network.md).
struct CoopsAnswer {
  core::StationId<core::provider::Coops> id;
  CoopsPick pick;
  friend bool operator==(const CoopsAnswer&, const CoopsAnswer&) = default;
};
struct UsgsAnswer {
  core::StationId<core::provider::Usgs> id;
  core::usgs::ByParameter series;
  /// The series that the site has.
  core::usgs::SeriesSet site;
  friend bool operator==(const UsgsAnswer&, const UsgsAnswer&) = default;
};
using AnsweredStation = std::variant<CoopsAnswer, UsgsAnswer, NdbcStation>;

/// What a network answered, and the question (docs/phase6-design.md section
/// 5).
struct SessionAnswer {
  core::ResolvedRange range;
  AnsweredStation station;
  /// When the answer came.
  core::Time fetched;
  core::StationText name;
  core::Location location;
  std::vector<AnswerSeries> series{};
  friend bool operator==(const SessionAnswer&, const SessionAnswer&) = default;
};

// ---- the file ------------------------------------------------------------

/// For information only: opening a session changes no setting (decision 140).
struct SessionDisplay {
  /// nullopt for one that this version does not know.
  std::optional<core::UnitSystem> units{};
  /// As the setting `defaults/displayZone` has it.
  core::StationText zone;
  friend bool operator==(const SessionDisplay&,
                         const SessionDisplay&) = default;
};

struct SessionFile {
  /// The version of MetOceanViewer that wrote it.
  core::StationText application;
  std::chrono::sys_seconds saved;
  SessionDisplay display;
  SessionWork work;
  SessionView view;
  std::vector<SessionAnswer> answers{};
  friend bool operator==(const SessionFile&, const SessionFile&) = default;
};

/// What of a session is kept in memory, in bytes: what session_limits limits
/// to `memory_bytes`. A value takes 16, a time 8 and a mark 48, and a series
/// and an axis 64 each besides. So the size of a session is that of its layers
/// and answers added up; axes that are equal count once within a layer only.
[[nodiscard]] std::uint64_t session_load(const core::StationTable& table);
[[nodiscard]] std::uint64_t session_load(
    std::span<const core::HighWaterMark> marks) noexcept;
[[nodiscard]] std::uint64_t session_load(
    const core::TimeSeries& series) noexcept;

/// What one layer or one answer takes of what a session has room for.
struct SessionShare {
  /// Of `memory_bytes`.
  std::uint64_t memory;
  /// Of `header_line_bytes`; nothing of an answer.
  std::uint64_t header;
  friend constexpr bool operator==(const SessionShare&,
                                   const SessionShare&) = default;
};
/// The share of a layer or an answer that a session can hold; for another, what
/// check_session would say of it. A session holds all those whose shares fit
/// together, but for what lines 1 and 2 have beside the layers.
[[nodiscard]] std::expected<SessionShare, FormatError> session_share(
    const SessionLayer& layer);
[[nodiscard]] std::expected<SessionShare, FormatError> session_share(
    const SessionAnswer& answer);

/// Takes the answers out of `session` that keep it from being written: one that
/// no session can hold, and one that has no room beside the layers and the
/// answers before it. They can be fetched again, and what the user has made
/// cannot. Returned in their order.
[[nodiscard]] std::vector<SessionAnswer> take_answers_without_room(
    SessionFile& session);

/// Whether `session` can be written: the first thing the format cannot hold,
/// as the FormatError that write_session gives. `over_limit` names the limit;
/// the other codes are for text that is not UTF-8 (`bad_encoding`), a unit
/// whose name reads back as another (`noncanonical_unit`), a time that no file
/// holds (`time_out_of_range`), and a place, number or combination that no
/// reader gives (`bad_option`). Its time is that of the text of line 2 and of
/// the answers' lines, which it measures, and O(1) in the values, O(n) in the
/// times: some 0.1 s at the limits.
[[nodiscard]] std::expected<void, FormatError> check_session(
    const SessionFile& session);

/// Writes `session` to `path`, gzipped, in one step (write_file_atomic): an
/// error or a stop, polled at each line and each 64 KiB, leaves `path` as it
/// was. Memory: one line and zlib's; no data are copied. Blocking I/O: call it
/// from a worker.
[[nodiscard]] std::expected<void, Error> write_session(
    const std::filesystem::path& path, const SessionFile& session,
    const StopToken& stop = {});

/// The lines of a session, not gzipped (for tests and tools; the reader takes
/// both).
[[nodiscard]] std::expected<std::string, FormatError> format_session(
    const SessionFile& session);

/// Reads a session, gzipped or not. The limits are session_limits'; of `ctx`,
/// the stop is used, and `max_result_bytes` where it is less than
/// `memory_bytes`.
///
/// Errors: `not_this_format`, `bad_version`, `unsupported_version` (a newer
/// major version) and `unsupported_feature` (line 1 asks for something that
/// this version does not know) say that nothing of the file can be read;
/// ParseError `wrong_order` that its lines are in another order; any other
/// that it is damaged, with the line. `over_limit` is a session that is within
/// the limits as it was written, but would not be when it is written again.
///
/// A file of a newer minor version is read as far as it is known, with the
/// warning `minor_newer`; each `session_..._dropped` names a part that was left
/// out, whatever referred to it included, and `session_measure_replaced` and
/// `newer_content_ignored` what was read as something else or as nothing.
/// Saving over such a file would lose the rest.
[[nodiscard]] std::expected<Read<SessionFile>, Error> read_session(
    const std::filesystem::path& path, const ReadContext& ctx);
[[nodiscard]] std::expected<Read<SessionFile>, Error> parse_session(
    std::span<const std::byte> bytes, const ReadContext& ctx);

}  // namespace mov::io
