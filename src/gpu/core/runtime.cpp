// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include <granit/gpu/backend.h>

#include <caors/platform/build_info.h>
#include <caors/version.h>

static_assert(caors::target_os == caors::operating_system::GRANIT_GPU_TARGET_OS,
              "CaorsBuild 目标系统与 C++ 编译目标不一致");
#ifdef GRANIT_GPU_FRONTEND
static_assert(caors::target_compiler == caors::compiler::GRANIT_GPU_FRONTEND,
              "CaorsBuild 编译器与 C++ 前端不一致");
#endif

static_assert(caors::k_version_string == GRANIT_CAORS_VERSION, "Caors 公共头与固定版本不一致");

namespace granit::gpu {

bool runtime_version_matches() noexcept { return caors::get_version() == caors::k_version; }

} // namespace granit::gpu
