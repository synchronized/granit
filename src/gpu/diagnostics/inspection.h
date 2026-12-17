// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once
#include "command/recording.h"

namespace granit::gpu::detail {
// 队列代和诊断号使用独立序列，耗尽后均不复用。
inline std::uint64_t next_serial(std::atomic<std::uint64_t>& last) noexcept {
  auto value = last.load(std::memory_order_relaxed);
  while (value != UINT64_MAX) {
    if (last.compare_exchange_weak(value, value + 1, std::memory_order_relaxed))
      return value + 1;
  }
  return 0;
}

// 保活图从管线、绑定组、视图单向指向其依赖，深度由资源类型限制。
// 不用引用计数推断持有者，也不为去重临时分配。遇到第一条放不下的路径即停止。
struct inspection_writer {
  std::span<resource_info> output;
  inspection result{};
  bool exhausted{};

  bool append(const retained& object, std::optional<std::size_t> parent = {}) noexcept {
    if (!object)
      return true;
    if (result.written == output.size()) {
      result.truncated = true;
      return false;
    }
    if (!object->diagnostic_id) {
      static std::atomic<std::uint64_t> last_id{};
      object->diagnostic_id = next_serial(last_id);
      if (!object->diagnostic_id) {
        exhausted = true;
        return false;
      }
    }
    const auto index = result.written++;
    auto& row = output[index];
    row = {object->diagnostic_id, object->kind, parent, object->public_ids};
    if (object->debug_name)
      row.debug_name = *object->debug_name;
    if (object->native) {
      row.logical_bytes = object->native->charge.logical;
      row.backing_bytes = object->native->charge.bytes;
    }
    if (!append(object->parent, index))
      return false;
    if (object->bindings)
      for (const auto& dep : object->bindings->dependencies)
        if (!append(dep, index))
          return false;
    return true;
  }

  caors::result<inspection> finish() const noexcept {
    if (exhausted)
      return caors::unexpected{caors::error{caors::errc::out_of_memory}};
    return result;
  }

  caors::result<inspection> commands(const recorded_work& work) noexcept {
    for (const auto& use : work.uses)
      if (!use.visit_resources([&](const retained& r) { return append(r); }))
        break;
    return finish();
  }
};
} // namespace granit::gpu::detail
