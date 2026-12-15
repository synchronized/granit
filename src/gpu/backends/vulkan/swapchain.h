// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once

#include "device.h"

namespace granit::gpu::detail {

// 信号量由当前取得的交换链图像持有，提交期间借用。
const VkSemaphore* render_signal(native_chain& target) noexcept;

} // namespace granit::gpu::detail
