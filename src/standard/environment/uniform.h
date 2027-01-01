// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once
#include <granit/standard/environment/environment.h>

namespace granit::rendering::detail {
[[nodiscard]] std::array<caors::vec3, 6> ambient_axes(const environment_asset& asset) noexcept;
[[nodiscard]] bool uniform_environment(const environment_asset& asset) noexcept;
}
