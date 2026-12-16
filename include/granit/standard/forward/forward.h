// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once
#include <granit/standard/forward/opaque.h>
#include <granit/standard/post/post.h>
#include <span>

namespace granit::rendering {
/** 标准 Forward 组合及其输出键。宿主追加输出特性后按视图实例化。 */
struct forward_recipe {
  pipeline_definition definition;
  key<render_graph::version> hdr, depth, color;

  /** 设备线程组合已准备的 RGBA16F 场景和色调映射，自动登记场景使用的阴影。
   * filters 只在调用期间借用，按顺序处理线性颜色，sRGB 编码只能放在末尾。
   */
  [[nodiscard]] static material_result<forward_recipe>
  compose(const forward_opaque& scene, const post_filter& tone, manual_exposure exposure,
          std::span<const post_filter> filters = {});
};
} // namespace granit::rendering
