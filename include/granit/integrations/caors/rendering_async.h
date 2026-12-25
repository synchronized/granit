// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once
#include <granit/integrations/caors/gpu_async.h>
#include <granit/rendering/material.h>

namespace granit::rendering {
namespace detail {
struct pipeline_async {
  // 独占请求各有一个等待槽。多个分支可在同一轮完成，只需唤醒一次。
  template <class Request> struct subscription final : gpu::detail::notification {
    Request& request;
    caors::completion_source<void>& source;

    subscription(Request& op, caors::completion_source<void>& producer) noexcept
        : notification{nullptr, notify}, request(op), source(producer) {
      request.watch(this);
    }
    subscription(const subscription&) = delete;
    ~subscription() { request.watch(nullptr); }

    static void notify(notification* node) noexcept {
      static_cast<subscription*>(node)->source.try_set_value();
    }
  };

  template <class T, class Request> struct pending {
    const gpu::device& device;
    Request& request;

    friend caors::task<gpu::await_result<T, material_issue>> caors_as_task(caors::scope& owner,
                                                                           pending op) {
      using error = typename gpu::await_result<T, material_issue>::error_type;
      auto token = co_await caors::this_coro::cancellation_token{};
      while (!token.stop_requested()) {
        auto ready = op.request.try_take(op.device);
        if (ready) {
          if (!*ready)
            co_return caors::unexpected{error{ready->error()}};
          co_return std::move(*ready).value();
        }
        auto pair = caors::make_unique_completion<void>(owner);
        if (!pair)
          co_return caors::unexpected{error{pair.error()}};
        // 设备线程串行登记和推进。取消、登记失败或恢复时先解绑，再释放或消费请求。
        subscription<Request> guard(op.request, pair->first);
        auto result = co_await std::move(pair->second).observe();
        if (!result)
          co_return caors::unexpected{error{result.error()}};
      }
      co_return caors::unexpected{
          error{caors::operation_failure{caors::operation_errc::cancelled}}};
    }
  };
};
} // namespace detail

/** 在设备执行器上移交绘制管线请求。设备须原位存活到任务结束，取消后仍须推进实例。 */
inline caors::task<gpu::await_result<gpu::graphics_pipeline, material_issue>>
await_draw_pipeline(const gpu::device& device, draw_pipeline_request request) {
  co_return co_await detail::pipeline_async::pending<gpu::graphics_pipeline, draw_pipeline_request>{
      device, request};
}
inline auto await_draw_pipeline(const gpu::device&&, draw_pipeline_request) = delete;
} // namespace granit::rendering
