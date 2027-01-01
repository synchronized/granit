// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once
#include <granit/standard/environment/environment.h>

namespace granit::rendering::detail {
[[nodiscard]] bool uniform_environment(const environment_asset& asset) noexcept;
}
