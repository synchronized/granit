// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include <granit/gpu/backend.h>

#include <caors/version.h>

static_assert(caors::k_version_string == GRANIT_CAORS_VERSION, "Caors 公共头与固定版本不一致");

namespace granit::gpu {

bool runtime_version_matches() noexcept { return caors::get_version() == caors::k_version; }

} // namespace granit::gpu
