// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <chrono>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <optional>
#include <span>
#include <variant>

#include "mov/core/datum.hpp"
#include "mov/core/geo.hpp"
#include "mov/core/hwm.hpp"
#include "mov/core/series_settings.hpp"
#include "mov/core/station_table.hpp"
#include "mov/core/unit_system.hpp"
#include "mov/core/units.hpp"
#include "mov/io/adcirc_ascii.hpp"
#include "mov/io/adcirc_netcdf.hpp"
#include "mov/io/file_type.hpp"
#include "mov/view/class_limits.hpp"
#include "mov/view/run_form.hpp"
#include "mov/view/settings.hpp"

/// What Add data asks of a file that does not say it itself, and what is read
/// once it is answered (docs/phase6-design.md section 2.3). A form is what the
/// pane shows and changes; `plan_of` makes a LayerPlan of it, which is all the
/// reader and the layer need. Only values: nothing here touches a file.
namespace mov::view {

// ---- What is asked ----

/// Of a file of high-water marks: the unit of its heights, and the limits of
/// the classes that its layer starts with, in that unit and as they are typed.
struct HwmForm {
  ClassLimits limits;
  friend bool operator==(const HwmForm&, const HwmForm&) = default;
};
/// The form for heights in `unit`: the classes of new layers in it.
[[nodiscard]] HwmForm hwm_form(core::MarkUnit unit,
                               const HwmClassDefaults& classes);
/// The form as it is first shown: in the unit the user reads heights in.
[[nodiscard]] HwmForm hwm_form(core::UnitSystem units,
                               const HwmClassDefaults& classes);

/// One alternative for each kind of file that asks something.
using AddForm = std::variant<HwmForm, RunForm>;

/// How far the user is with a form.
enum class FormState : std::uint8_t {
  /// Every question is answered: plan_of has a plan.
  complete,
  /// Something is not answered yet, or a worker still looks at an answer.
  open,
  /// An answer does not go with the file.
  wrong,
};
[[nodiscard]] FormState state_of(const AddForm& form);

/// Whether a file with this form, complete, may be read though nobody saw the
/// form (view::may_go_unseen of a run). Not marks: the unit that they start
/// with is the user's, not the file's.
[[nodiscard]] bool may_go_unseen(const AddForm& form);

// ---- What is read ----

/// A file that says all of it itself, or whose reader asks for nothing.
struct AsDetected {
  io::FileType kind;
  friend bool operator==(const AsDetected&, const AsDetected&) = default;
};
/// A file of marks, and the classes that its layer starts with.
struct HwmPlan {
  core::MarkUnit unit;
  core::ErrorClasses classes;
  friend bool operator==(const HwmPlan&, const HwmPlan&) = default;
};
/// What io::read_adcirc_ascii is given besides the output itself.
struct AsciiRead {
  std::filesystem::path station_file;
  core::Epsg crs;
  io::AxisOrder axes;
  io::AdcircAsciiRequest request;
  friend bool operator==(const AsciiRead&, const AsciiRead&) = default;
};
/// An output of ADCIRC, the datum of its water levels, if the user states one,
/// and how much later it is drawn.
struct RunPlan {
  std::variant<AsciiRead, io::AdcircNcRequest> read;
  std::optional<core::VerticalDatum> datum{};
  std::chrono::milliseconds later{};
  friend bool operator==(const RunPlan&, const RunPlan&) = default;
};
/// How a file is read, and what its layer is given besides.
using LayerPlan = std::variant<AsDetected, HwmPlan, RunPlan>;

/// Whether `plan` is read on the netCDF queue, as every reader that calls
/// netCDF-C is, and not on the pool.
[[nodiscard]] bool reads_netcdf(const LayerPlan& plan);

/// The settings of a layer read as `plan` says, whose table has `schema`: how
/// much later it is, and the datum that was stated, of the series that leave it
/// open. An error is a fault
/// of the program: the statement does not fit the series that the plan asked
/// for.
[[nodiscard]] std::expected<core::SeriesSettings, core::SettingsError>
settings_of(const LayerPlan& plan, std::span<const core::SeriesMeta> schema);

/// The plan of a form that is complete; none of another.
[[nodiscard]] std::optional<LayerPlan> plan_of(const AddForm& form);

}  // namespace mov::view
