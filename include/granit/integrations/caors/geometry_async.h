// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once
#include <granit/integrations/caors/gpu_async.h>
#include <granit/rendering/geometry_upload.h>

namespace granit::rendering {
namespace detail {
struct geometry_async {
  static auto pending(geometry_upload_request& op) { return op.pending(); }
  static auto submitted(const geometry_upload_request& op) { return op.submitted(); }
  static auto record(geometry_upload_request& op, const gpu::device& d, gpu::buffer b) {
    return op.record(d, std::move(b));
  }
};
}
/** 在设备执行器上等待上传。借用设备至协程结束，宿主交替推进实例与执行器。 */
inline caors::task<gpu::await_result<geometry>> await_geometry(const gpu::device& device,
                                                               geometry_upload_request op) {
  using access = detail::geometry_async;
  using error = gpu::await_result<geometry>::error_type;
  auto token = co_await caors::this_coro::cancellation_token{};
  while (!token.stop_requested()) {
    auto result = op.try_take(device);
    if (result) {
      if (!*result)
        co_return caors::unexpected{error{result->error()}};
      co_return std::move(*result).value();
    }
    if (auto* opening = access::pending(op)) {
      auto ready = co_await std::move(*opening);
      if (!ready) {
        co_return caors::unexpected{std::visit(
            [](auto reason) -> error {
              if constexpr (std::is_same_v<decltype(reason), gpu::request_error>)
                return reason.reason;
              else
                return reason;
            },
            ready.error())};
      }
      if (token.stop_requested())
        break;
      auto recorded = access::record(op, device, std::move(ready).value());
      if (!recorded)
        co_return caors::unexpected{error{recorded.error()}};
    } else if (auto* submitted = access::submitted(op)) {
      auto done = co_await gpu::submission(*submitted);
      if (!done)
        co_return caors::unexpected{done.error()};
    } else {
      // 仅队列容量不足且命令仍可用时重试，已接纳的提交绝不重放。
      auto next = co_await caors::yield{};
      if (!next)
        co_return caors::unexpected{error{next.error()}};
    }
  }
  co_return caors::unexpected{error{caors::error{caors::errc::cancelled}}};
}
inline auto await_geometry(const gpu::device&&, geometry_upload_request) = delete;
} // namespace granit::rendering
