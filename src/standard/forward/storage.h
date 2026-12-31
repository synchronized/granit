// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once
#include "../../gpu/device_borrow.h"
#include <array>
#include <memory>

namespace granit::rendering::detail {
// 每个视图的天空、场景和各阴影层独占各自的池。布局和天空环境在视图换主前固定。
struct forward_storage {
  gpu::bind_group_layout layout;
  gpu::buffer_desc desc{};
  gpu::buffer buffer;
  gpu::bind_group sky;
  std::optional<gpu::submission> upload;

  bool fits(gpu::buffer_desc wanted) const {
    // 实例流只读本次上传的前缀。数量缩到一半以下时归还大缓冲。
    if (wanted.size > desc.size || desc.size - wanted.size > wanted.size)
      return false;
    wanted.size = desc.size;
    return desc == wanted && !buffer.empty();
  }

  bool idle(const gpu::device& d) const {
    if (buffer.empty())
      return true;
    if (sky.empty())
      return gpu::detail::device_borrow::buffer_idle(d, buffer.ref());
    // 天空常量只被本组和上传命令引用。组本身持有缓冲，单独检查上传与组的使用。
    auto done = d.default_queue().reached(upload->point());
    return done && *done && gpu::detail::device_borrow::group_idle(d, sky.ref());
  }
};

struct forward_pool {
  std::array<std::shared_ptr<forward_storage>, 2> slots{};

  std::shared_ptr<forward_storage> take(const gpu::device& d) {
    // 图和旧配方共享存储。两个槽都忙时按原路径创建临时资源，不阻塞也不扩大池。
    for (auto& slot : slots) {
      if (!slot)
        slot = std::make_shared<forward_storage>();
      if (slot.use_count() == 1 && slot->idle(d))
        return slot;
    }
    return {};
  }
};
} // namespace granit::rendering::detail
