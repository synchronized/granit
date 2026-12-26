// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once
#include <granit/integrations/caors/rendering_async.h>
#include <granit/standard/environment/environment.h>
#include <granit/standard/forward/forward.h>
#include <granit/standard/post/post.h>

namespace granit::rendering {
/** 在设备执行器上移交请求，宿主仍须推进原实例。取消不会撤回已接纳的工作。 */
inline auto caors_as_task(caors::scope& owner, environment_request request) {
  return detail::compound_async::run<environment_map, environment_issue>(owner, std::move(request));
}
/** 在设备执行器上移交请求，宿主仍须推进原实例。取消不会撤回已接纳的工作。 */
inline auto caors_as_task(caors::scope& owner, post_request request) {
  return detail::compound_async::run<post_filter, material_issue>(owner, std::move(request));
}
/** 等待天空或不透明绘制准备就绪。 */
inline auto caors_as_task(caors::scope& owner, opaque_request request) {
  return detail::compound_async::run<forward_opaque, material_issue>(owner, std::move(request));
}
/** 仅等待本次准备，视图继续持有阴影缓存。 */
inline auto caors_as_task(caors::scope& owner, forward_view_state::request request) {
  return detail::compound_async::run<forward_recipe, material_issue>(owner, std::move(request));
}
} // namespace granit::rendering
