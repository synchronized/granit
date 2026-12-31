// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once
#include <granit/integrations/caors/gpu_async.h>

namespace granit::gpu {
namespace detail {
struct compound_async {
  // 独占请求各有一个等待槽。多个分支可在同一轮完成，只需唤醒一次。
  template <class Request> struct subscription final : gpu::detail::notification {
    Request& request;
    caors::completion_source<void>& source;

    void bind(bool attach) noexcept {
      if constexpr (requires { request.watch(this); })
        request.watch(attach ? this : nullptr);
      else
        request.watch(*this, attach);
    }
    subscription(Request& op, caors::completion_source<void>& producer) noexcept
        : notification{nullptr, notify}, request(op), source(producer) {
      bind(true);
    }
    subscription(const subscription&) = delete;
    ~subscription() { bind(false); }

    static void notify(notification* node) noexcept {
      static_cast<subscription*>(node)->source.try_set_value();
    }
  };

  template <class T, class E, bool Queued = false, class Request>
  static caors::task<gpu::await_result<T, E>> run(caors::scope& owner, Request request) {
    using error = typename gpu::await_result<T, E>::error_type;
    auto token = co_await caors::this_coro::cancellation_token{};
    while (!token.stop_requested()) {
      auto ready = [&] {
        if constexpr (Queued)
          return request.advance_queued_async();
        else
          return request.advance_async();
      }();
      if (ready) {
        if (!*ready)
          co_return caors::unexpected{error{ready->error()}};
        co_return std::move(*ready).value();
      }
      auto pair = caors::make_unique_completion<void>(owner);
      if (!pair)
        co_return caors::unexpected{error{pair.error()}};
      // 设备线程串行登记和推进。取消、登记失败或恢复时先解绑，再释放或消费请求。
      subscription<Request> guard(request, pair->first);
      auto result = co_await std::move(pair->second).observe();
      if (!result)
        co_return caors::unexpected{error{result.error()}};
    }
    co_return caors::unexpected{error{caors::operation_failure{caors::operation_errc::cancelled}}};
  }
};
} // namespace detail
} // namespace granit::gpu
