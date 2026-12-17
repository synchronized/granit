// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include <caors/base/result.h>
#include <caors/math/projection.h>
#include <caors/version.h>

#include <cmath>
#include <type_traits>

#if !defined(GLM_FORCE_DEPTH_ZERO_TO_ONE) || defined(GLM_FORCE_LEFT_HANDED) ||                     \
    defined(GLM_FORCE_DEFAULT_ALIGNED_GENTYPES)
#error "Caors 数学接口需要右手系、零到一深度和默认紧凑布局"
#endif

using namespace caors::math;
static_assert(caors::k_version_string == EXPECTED_CAORS);
static_assert(!std::is_constructible_v<bool, caors::error>);
static_assert(sizeof(vec3_t<float>) == 12 && alignof(vec3_t<float>) == alignof(float));
static_assert(sizeof(mat4_t<float>) == 64 && alignof(mat4_t<float>) == alignof(float));

int main() {
  const caors::result<int> failure = caors::unexpected{caors::error{caors::errc::unsupported}};
  if (failure || failure.error().code() != caors::make_error_code(caors::errc::unsupported)) {
    return 1;
  }
  // 右手相机朝向负 Z，透视除法后近、远平面分别映射为 0 和 1。
  const auto projection = perspective(1.0f, 1.0f, 1.0f, 10.0f);
  const auto depth = [&](float z) {
    const auto clip = projection * vec4_t<float>{0.0f, 0.0f, z, 1.0f};
    return clip.z / clip.w;
  };
  return std::abs(depth(-1.0f)) < 1e-6f && std::abs(depth(-10.0f) - 1.0f) < 1e-6f ? 0 : 2;
}
