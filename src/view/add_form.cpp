// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/view/add_form.hpp"

#include <expected>
#include <variant>
#include <vector>

#include "mov/core/hwm.hpp"
#include "mov/core/unit_system.hpp"
#include "mov/view/add_data.hpp"
#include "mov/view/settings.hpp"

namespace mov::view {

namespace {

using Completed = std::expected<LayerPlan, std::vector<MissingOption>>;

[[nodiscard]] Completed complete_marks(const MarksForm& form) {
  if (not form.classes) {
    return std::unexpected{std::vector{MissingOption::classes}};
  }
  return MarksPlan{.unit = form.unit, .classes = *form.classes};
}

}  // namespace

MarksForm marks_form(core::UnitSystem units, const MarkClassDefaults& classes) {
  const core::MarkUnit unit = units == core::UnitSystem::english
                                  ? core::MarkUnit::foot
                                  : core::MarkUnit::meter;
  return {.unit = unit, .classes = classes.for_unit(unit)};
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
