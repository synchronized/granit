// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once
#include <caors/execution/manual_executor.h>
#include <exception>
#include <granit/integrations/caors/geometry_async.h>
#include <stdexcept>

namespace viewer {
struct stopped {};

// 仅对没有完成通知的分步操作使用。执行器每轮只取一项，重试前必经宿主推进。
inline caors::task<void> next_tick() {
  auto token = co_await caors::this_coro::cancellation_token{};
  if (token.stop_requested())
    throw stopped{};
  if (!(co_await caors::yield{}))
    throw std::runtime_error("viewer yield failed");
  if (token.stop_requested())
    throw stopped{};
}

// 宿主持有实例及窗口，直至 tick 返回完成。关闭期间仍须回到平台事件循环。
class application {
  granit::gpu::instance& root;
  caors::manual_executor render{8, 8};
  caors::async_runtime runtime;
  std::exception_ptr failure;
  bool closing = false;
  bool ran_task = false;
  caors::join_handle<void> task;

  caors::task<void> observe(caors::task<void> work) {
    try {
      co_await std::move(work);
    } catch (...) {
      failure = std::current_exception();
    }
  }

public:
  application(granit::gpu::instance& instance, caors::task<void> work)
      : root(instance), task(runtime.root_scope()
                                 .spawn(observe(std::move(work)), caors::executor_ref{render})
                                 .value()) {}
  void cancel() { runtime.request_cancel(); }

  bool waiting() const noexcept { return !closing && !ran_task; }

  bool tick() {
    return tick([] { return true; });
  }

  template <class Drain> bool tick(Drain drain) {
    root.poll();
    ran_task = render.poll_n(1) != 0;
    if (!closing && task.ready() && runtime.drained()) {
      auto result = std::move(task).try_get();
      if (!result.ok() && !failure) {
        // 首次迭代前关闭时，执行器可能直接取消任务，不会进入 observe。
        if (result.error().code == caors::operation_errc::cancelled)
          failure = std::make_exception_ptr(stopped{});
        else
          failure = std::make_exception_ptr(std::runtime_error("viewer task failed"));
      }
      runtime.close();
      root.request_close();
      closing = true;
    }
    // 任务退出后再收回借用的后台服务，和 GPU 同时排空。
    if (!closing || !drain() || !root.close_status().drained())
      return false;
    render.close();
    if (!root.close_status().error().ok())
      throw std::runtime_error("viewer close failed");
    if (failure)
      std::rethrow_exception(failure);
    return true;
  }
};
} // namespace viewer
