// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once
#include "../../gpu/device_borrow.h"
#include <array>
#include <memory>

namespace granit::rendering::detail {
// 每个视图的天空、场景和各阴影层独占各自的池。场景布局可随透明物体切换。
struct forward_storage {
  std::uint64_t limit{UINT64_MAX};
  std::size_t binding_count{};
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
  std::array<std::shared_ptr<forward_storage>, 3> slots{};
  std::uint64_t extra_bytes{};

  void set_budget(std::uint64_t bytes) {
    extra_bytes = bytes;
    // 仅撤回缓存持有，旧配方与命令继续独立保活。
    if (slots[2] && (!bytes || slots[2]->desc.size > bytes))
      slots[2].reset();
  }

  std::shared_ptr<forward_storage> take(const gpu::device& d, gpu::upload_policy uploads) {
    // 排队上传时，上一轮的图和在途命令可能同时保活两个槽。只在此时按需启用第三槽。
    const auto count = extra_bytes && uploads == gpu::upload_policy::queued ? 3u : 2u;
    for (unsigned i = 0; i < count; ++i) {
      auto& slot = slots[i];
      if (!slot)
        slot = std::make_shared<forward_storage>();
      if (slot.use_count() == 1 && slot->idle(d)) {
        if (i == 2)
          slot->limit = extra_bytes;
        return slot;
      }
    }
    return {};
  }
};
} // namespace granit::rendering::detail
