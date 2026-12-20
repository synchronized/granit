// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once

#include <caors/async/completion.h>
#include <granit/gpu/device.h>

#include <algorithm>
#include <cstddef>
#include <memory>
#include <new>
#include <type_traits>
#include <utility>

namespace granit::integration {
/**
 * @brief 在设备线程串行登记和推进 GPU 观察。宿主负责推进实例和执行器。
 *
 * 借用的作用域须活过适配器。取消等待不撤回登记或 GPU 提交。
 * 正常退出时先 close，再推进至 empty。提前析构放弃未取结果并向等待者报告取消，
 * 宿主仍须排空设备和执行器。不可在推进过程中销毁适配器。
 */
class gpu_async {
  struct entry {
    std::unique_ptr<entry> next;
    virtual ~entry() = default;
    virtual bool check() noexcept = 0;
  };

  template <class R, class Op> struct pending final : entry {
    caors::completion_source<R> source;
    std::remove_cvref_t<Op> operation;

    pending(caors::completion_source<R>&& producer, Op&& input) noexcept
        : source(std::move(producer)), operation(std::forward<Op>(input)) {}

    bool check() noexcept override {
      auto result = [&] {
        if constexpr (requires { operation.try_take(); })
          return operation.try_take();
        else
          return operation.status();
      }();
      if (!result)
        return false;
      source.try_set_value(std::move(*result));
      return true;
    }
  };

  template <class R>
  using registration = caors::result<caors::unique_operation<R>, caors::submit_error>;

public:
  /** @brief capacity 为同时在途的登记上限，零表示不接纳。 */
  explicit gpu_async(caors::scope& owner, std::size_t capacity) noexcept
      : owner_(owner), capacity_(capacity) {}
  gpu_async(const gpu_async&) = delete;
  gpu_async& operator=(const gpu_async&) = delete;
  ~gpu_async() {
    close();
    while (!empty())
      pop();
  }

  /** @brief 仅在登记成功时移入请求。失败时调用方仍可直接取值。 */
  template <class T>
  [[nodiscard]] registration<caors::result<T, gpu::request_error>>
  watch(gpu::request<T>&& request) {
    return add<caors::result<T, gpu::request_error>>(std::move(request));
  }

  /** @brief 保存一份提交观察者。提交终态不代表回读成功。 */
  [[nodiscard]] registration<caors::result<void>> watch(const gpu::submission& observer) {
    return add<caors::result<void>>(observer);
  }

  /** @brief 保存一份回读观察者，独立交付回读结果。 */
  [[nodiscard]] registration<caors::result<gpu::readback_data>>
  watch(const gpu::readback& download) {
    return add<caors::result<gpu::readback_data>>(download);
  }

  /** @brief 停止新登记，已登记项继续推进。 */
  void close() noexcept { closed_ = true; }

  /** @brief 仅反映本适配器的登记项，不代表设备或作用域已排空。 */
  [[nodiscard]] bool empty() const noexcept { return size_ == 0; }

  /** @brief 最多检查 limit 项，每项每轮至多一次。返回本轮交付数，重入返回零。 */
  std::size_t poll(std::size_t limit) noexcept {
    if (polling_)
      return 0;
    polling_ = true;
    auto count = std::min(limit, size_);
    std::size_t completed = 0;
    for (std::size_t i = 0; i < count; ++i) {
      if (head_->check()) {
        pop();
        ++completed;
      } else {
        push(pop());
      }
    }
    polling_ = false;
    return completed;
  }

private:
  template <class R, class Op> registration<R> add(Op&& input) {
    if (closed_)
      return caors::unexpected{caors::submit_error::closed};
    if (size_ == capacity_)
      return caors::unexpected{caors::submit_error::full};
    auto pair = caors::make_unique_completion<R>(owner_);
    if (!pair)
      return caors::unexpected{pair.error()};
    // 分配失败时不执行构造，调用方的请求仍完整。观察者按值复制。
    using item = pending<R, Op>;
    std::unique_ptr<entry> node{new (std::nothrow)
                                    item(std::move(pair->first), std::forward<Op>(input))};
    if (!node)
      return caors::unexpected{caors::submit_error::out_of_memory};
    push(std::move(node));
    return std::move(pair->second);
  }

  void push(std::unique_ptr<entry> node) noexcept {
    auto* last = node.get();
    (tail_ ? tail_->next : head_) = std::move(node);
    tail_ = last;
    ++size_;
  }

  std::unique_ptr<entry> pop() noexcept {
    auto first = std::move(head_);
    head_ = std::move(first->next);
    if (!head_)
      tail_ = nullptr;
    --size_;
    return first;
  }

  caors::scope& owner_;
  std::size_t capacity_;
  std::size_t size_{};
  std::unique_ptr<entry> head_;
  entry* tail_{};
  bool closed_{};
  bool polling_{};
};
} // namespace granit::integration
