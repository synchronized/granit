// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once
#include <granit/integrations/caors/rendering_async.h>
#include <granit/standard/post/post.h>

namespace granit::rendering {
/** 在设备执行器上移交后处理请求。设备须原位存活到任务结束，取消不撤销已接纳的工作。 */
inline caors::task<gpu::await_result<post_filter, material_issue>>
await_post(const gpu::device& device, post_request request) {
  co_return co_await detail::pipeline_async::pending<post_filter, post_request>{device, request};
}
inline auto await_post(const gpu::device&&, post_request) = delete;
} // namespace granit::rendering
