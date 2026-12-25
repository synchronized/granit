// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once
#include <granit/integrations/caors/rendering_async.h>
#include <granit/standard/environment/environment.h>
#include <granit/standard/post/post.h>

namespace granit::rendering {
/** 在设备执行器上移交后处理请求。设备须原位存活到任务结束，取消不撤销已接纳的工作。 */
inline caors::task<gpu::await_result<post_filter, material_issue>>
await_post(const gpu::device& device, post_request request) {
  co_return co_await detail::compound_async::pending<post_filter, post_request>{device, request};
}
inline auto await_post(const gpu::device&&, post_request) = delete;

/** 在设备执行器上等待已烘焙环境的上传与视图创建。设备须原位存活至任务结束。 */
inline caors::task<gpu::await_result<environment_map, environment_issue>>
await_environment(const gpu::device& device, environment_request request) {
  co_return co_await detail::compound_async::pending<environment_map, environment_request,
                                                     environment_issue>{device, request};
}
inline auto await_environment(const gpu::device&&, environment_request) = delete;
} // namespace granit::rendering
