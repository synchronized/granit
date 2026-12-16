// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include <caors/base/error.h>
#include <granit/gpu/backend.h>

extern "C" const void* plugin_category() {
  return granit::gpu::runtime_version_matches() ? &caors::error_category() : nullptr;
}
