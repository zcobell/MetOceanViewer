// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <cstdint>
#include <expected>
#include <variant>
#include <vector>

#include "mov/core/hwm.hpp"
#include "mov/core/unit_system.hpp"
#include "mov/core/units.hpp"
#include "mov/io/file_type.hpp"

/// What Add data asks of a file that does not say it itself, and what is read
/// once it is answered (docs/phase6-design.md section 2.3). A form is what the
/// pane shows and changes; `complete` makes a LayerPlan of it, which is all the
/// reader and the layer need. Only values: nothing here touches a file.
namespace mov::view {

// ---- What is asked ----

/// Of a file of high-water marks: the unit of its heights.
struct MarksForm {
  core::LengthUnit unit;
  friend bool operator==(const MarksForm&, const MarksForm&) = default;
};
/// The form as it is first shown: the unit the user reads heights in.
[[nodiscard]] MarksForm marks_form(core::UnitSystem units) noexcept;

/// One alternative for each kind of file that asks something.
using AddForm = std::variant<MarksForm>;

// ---- What is read ----

/// A file that says all of it itself, or whose reader asks for nothing.
struct AsDetected {
  io::FileType kind;
  friend bool operator==(const AsDetected&, const AsDetected&) = default;
};
/// A file of marks, and the classes that its layer starts with.
struct MarksPlan {
  core::LengthUnit unit;
  core::ErrorClasses classes;
  friend bool operator==(const MarksPlan&, const MarksPlan&) = default;
};
/// How a file is read, and what its layer is given besides.
using LayerPlan = std::variant<AsDetected, MarksPlan>;

/// Whether `plan` is read on the netCDF queue, as every reader that calls
/// netCDF-C is, and not on the pool.
[[nodiscard]] bool reads_netcdf(const LayerPlan& plan) noexcept;

/// What a form still lacks.
enum class MissingOption : std::uint8_t {
  station_file,
  cold_start,
  crs,
  datum,
};

/// The plan of a form whose questions are all answered; else those that are
/// not, in the order the pane has them.
[[nodiscard]] std::expected<LayerPlan, std::vector<MissingOption>> complete(
    const AddForm& form);

}  // namespace mov::view
