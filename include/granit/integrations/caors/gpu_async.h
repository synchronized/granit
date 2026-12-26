// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once

#include <caors/async/completion.h>
#include <granit/gpu/device.h>
#include <memory>
#include <new>
#include <variant>

namespace granit::gpu {
/** 直接等待的单层结果。错误保留 GPU 诊断、作用域登记失败或协程等待失败。 */
template <class T, class E = caors::error>
using await_result =
    caors::result<T, std::variant<E, caors::submit_error, caors::operation_failure>>;

namespace detail {
template <class Op> auto inspect_async(Op& op) noexcept {
  if constexpr (requires { op.try_take(); })
    return op.try_take();
  else
    return op.status();
}

// 等待者可能先退出。生产端独立保活请求，收到终态后在原分配模块内释放。
template <class Op, class R> struct delivery final : notification {
  Op operation;
  caors::completion_source<R> producer;
  delivery(Op&& op, caors::completion_source<R>&& source) noexcept
      : notification{nullptr, finish}, operation(std::move(op)), producer(std::move(source)) {}
  static void finish(notification* node) noexcept {
    std::unique_ptr<delivery> self{static_cast<delivery*>(node)};
    auto value = inspect_async(self->operation);
    self->producer.try_set_value(std::move(*value));
  }
};

template <class T, class E, class Op>
caors::task<await_result<T, E>> await_gpu(caors::scope& owner, Op op) {
  using result = caors::result<T, E>;
  using output = await_result<T, E>;
  using error = typename output::error_type;
  auto value = inspect_async(op);
  if (!value) {
    auto pair = caors::make_unique_completion<result>(owner);
    if (!pair)
      co_return caors::unexpected{error{pair.error()}};
    auto* node = new (std::nothrow) delivery<Op, result>(std::move(op), std::move(pair->first));
    if (!node)
      co_return caors::unexpected{error{caors::submit_error::out_of_memory}};
    async_access::attach(node->operation, node);
    auto observed = co_await std::move(pair->second).observe();
    if (!observed)
      co_return caors::unexpected{error{observed.error()}};
    value.emplace(std::move(observed).value());
  }
  if (value->failed())
    co_return caors::unexpected{error{value->error()}};
  if constexpr (std::is_void_v<T>)
    co_return output{};
  else
    co_return output{std::move(*value).value()};
}
} // namespace detail

/** 在设备线程移交独占请求。宿主仍须推进实例及渲染执行器至排空。 */
template <class T> auto caors_as_task(caors::scope& owner, request<T> op) {
  return detail::await_gpu<T, request_error>(owner, std::move(op));
}
/** 等待一份提交观察。取消等待不撤回提交。 */
inline auto caors_as_task(caors::scope& owner, submission op) {
  return detail::await_gpu<void, caors::error>(owner, std::move(op));
}
/** 独立等待回读，返回的数据不借用设备。 */
inline auto caors_as_task(caors::scope& owner, readback op) {
  return detail::await_gpu<readback_data, caors::error>(owner, std::move(op));
}
/** 移交命令并等待队列给出最终接纳回执。仅容量不足时重试，提交完成须另等 observer。
 * 取消会放弃未接纳的命令。需要自行保留命令时使用 queue::submit。
 */
struct submit_request {
  queue target;
  command_buffer commands;
};
using submit_result =
    caors::result<submit_receipt, std::variant<caors::submit_error, caors::operation_failure>>;

/** 在设备执行器上等待接纳结果。拒绝及接纳不明也通过原始回执报告。 */
inline caors::task<submit_result> caors_as_task(caors::scope& owner, submit_request request) {
  using error = submit_result::error_type;
  auto token = co_await caors::this_coro::cancellation_token{};
  while (!token.stop_requested()) {
    auto receipt = request.target.submit(request.commands);
    if (!receipt.retry_after_poll())
      co_return receipt;
    auto pair = caors::make_unique_completion<void>(owner);
    if (!pair)
      co_return caors::unexpected{error{pair.error()}};
    struct progress final : detail::notification {
      queue& target;
      caors::completion_source<void>& source;
      progress(queue& q, caors::completion_source<void>& producer)
          : notification{nullptr, notify}, target(q), source(producer) {
        detail::async_access::watch_upload(target, {}, *this, true);
      }
      ~progress() { detail::async_access::watch_upload(target, {}, *this, false); }
      static void notify(notification* n) noexcept {
        static_cast<progress*>(n)->source.try_set_value();
      }
    } guard(request.target, pair->first);
    auto result = co_await std::move(pair->second).observe();
    if (!result)
      co_return caors::unexpected{error{result.error()}};
  }
  co_return caors::unexpected{error{caors::operation_failure{caors::operation_errc::cancelled}}};
}
} // namespace granit::gpu
