// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once
#include "pipeline/bindings.h"
#include <caors/containers/unordered_map.h>
#include <caors/containers/vector.h>

namespace granit::gpu::detail {

// 只接收已验证且规范化的模块、布局和管线。哈希仅用于定位候选桶。
std::uint64_t layout_hash(const resource_record& layout) noexcept;

class pipeline_cache {
public:
  // 命中时替换为共享记录，未命中时在发起异步创建前预留弱引用。
  bool reuse_or_track(std::uint64_t hash, retained& candidate);

private:
  using bucket = caors::vector<std::weak_ptr<resource_record>>;
  caors::unordered_map<std::uint64_t, bucket> buckets_;
  std::size_t next_sweep_{64};
};

} // namespace granit::gpu::detail
