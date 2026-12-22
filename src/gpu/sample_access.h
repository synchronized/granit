// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once
#include <granit/gpu/device.h>

namespace granit::gpu::detail {
// 仅内部绑定准备可使用独立身份。最后一份 link 释放时撤销身份，不延长设备寿命。
struct sample_access {
  template <request_stage Stage>
  caors::errc capture(const device& d, resource_ref<Stage>& ref,
                      sampling_layout sampling) noexcept {
    static_assert(Stage == request_stage::texture_view || Stage == request_stage::sampler);
    auto code = d.link_.retain_sample(ref.id_, Stage, sampling, owner_);
    if (code == caors::errc::success)
      ref = resource_ref<Stage>(owner_.identity());
    return code;
  }

private:
  link owner_;
};
} // namespace granit::gpu::detail
