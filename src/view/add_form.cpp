// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/view/add_form.hpp"

#include <expected>
#include <variant>
#include <vector>

#include "mov/core/hwm.hpp"
#include "mov/core/unit_system.hpp"
#include "mov/core/units.hpp"
#include "mov/view/add_data.hpp"

namespace mov::view {

namespace {

using Completed = std::expected<LayerPlan, std::vector<MissingOption>>;

[[nodiscard]] Completed complete_marks(const MarksForm& form) {
  return MarksPlan{.unit = form.unit,
                   .classes = form.unit == core::LengthUnit::foot
                                  ? core::ErrorClasses::feet_default()
                                  : core::ErrorClasses::meters_default()};
}

}  // namespace

MarksForm marks_form(core::UnitSystem units) noexcept {
  return {.unit = units == core::UnitSystem::english ? core::LengthUnit::foot
                                                     : core::LengthUnit::meter};
}

bool reads_netcdf(const LayerPlan& plan) noexcept {
  const auto* const detected = std::get_if<AsDetected>(&plan);
  return detected != nullptr and
         file_kind(detected->kind).route == AddRoute::read_netcdf;
}

Completed complete(const AddForm& form) {
  return std::visit(&complete_marks, form);
}

}  // namespace mov::view
