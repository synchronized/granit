// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once
#include <granit/gpu/shader/binding.h>

namespace granit::gpu::detail {
constexpr bool valid_sampling(binding_kind kind, sampling_layout s) noexcept {
  if (kind == binding_kind::texture)
    return s.dimension <= view_dimension::cube && s.sampler == sampler_kind::ordinary &&
           (s.sample_type == texture_sample_type::filterable_float ||
            (s.sample_type == texture_sample_type::depth && s.dimension == view_dimension::d2));
  if (kind == binding_kind::sampler)
    return s.dimension == view_dimension::d2 &&
           s.sample_type == texture_sample_type::filterable_float &&
           s.sampler <= sampler_kind::comparison;
  return s == sampling_layout{};
}
} // namespace granit::gpu::detail
