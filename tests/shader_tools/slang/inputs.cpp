// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include "../../support/shaders/native.h"
#include <array>
#include <granit/gpu/shader_library.h>

namespace gpu = granit::gpu;

// 本探针专测外部 slangc 的原始产物，不能通过 build_session 再编译一份替代。
namespace {
#ifdef __EMSCRIPTEN__
constexpr auto code = gpu::detail::shader_access::wgsl;
#else
constexpr auto code = gpu::detail::shader_access::validated_spirv;
#endif
#include "probe_inputs.inc"
}

gpu::shader_library probe_library() { return gpu::shader_library::load(artifacts()).value(); }
