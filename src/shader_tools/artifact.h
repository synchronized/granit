// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once
#include <granit/shader_tools/artifact.h>

namespace granit::shader_tools::detail {
build_result<void> validate_artifact(program_artifact& artifact, const validation_tools& tools,
                                     const caors::sha256_digest& plan, bool witness);
}
