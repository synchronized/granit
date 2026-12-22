// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include <caors/base/error.h>
#include <caors/containers/vector.h>
#include <granit/gpu/backend.h>

extern "C" const void* plugin_category() {
  return granit::gpu::runtime_version_matches() ? &caors::error_category() : nullptr;
}

void plugin_fill(caors::vector<int>& values) {
  caors::vector<int> local(1024, 42);
  if (local.get_allocator() == values.get_allocator())
    values.swap(local);
}
