// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once

#include <caors/containers/slot_map.h>

#include <memory>
#include <mutex>
#include <type_traits>
#include <utility>

namespace granit::gpu::detail {

// 同一底层记录可由多个公开身份共享，表锁内只统计成功发布且尚未撤销的身份。
struct publication_count {
  std::size_t public_ids{};
};

// 每个设备代、每种记录类型各持有一张表。句柄只在当前 Caors Runtime 内有效。
template <class Record> class resource_table {
  using storage = caors::slot_map<std::shared_ptr<Record>>;

public:
  using ref = typename storage::handle;

  explicit resource_table(caors::memory_resource* memory = nullptr) : slots_(memory) {}

  // 只发布构造完整的记录。插入异常时由调用栈上的强引用负责回收。
  [[nodiscard]] ref publish(std::shared_ptr<Record> record) {
    if (!record) {
      return {};
    }
    std::lock_guard lock(mutex_);
    auto id = slots_.emplace(std::move(record));
    if constexpr (std::is_base_of_v<publication_count, Record>) {
      if (auto* published = slots_.get(id))
        ++(*published)->public_ids;
    }
    return id;
  }

  // 校验和取得保活在同一临界区内完成，不能把稠密存储中的元素地址带出锁。
  [[nodiscard]] std::shared_ptr<Record> retain(ref id) const noexcept {
    std::lock_guard lock(mutex_);
    const auto* record = slots_.get(id);
    return record ? *record : nullptr;
  }

  // 同一操作的两项借用一起校验。回调只复制通过校验的强引用，不调用后端。
  template <class F> bool retain_pair(ref a, ref b, F accept) const noexcept {
    std::lock_guard lock(mutex_);
    auto* first = slots_.get(a);
    auto* second = slots_.get(b);
    return first && second && accept(*first, *second);
  }

  bool release(ref id) noexcept {
    std::shared_ptr<Record> retired;
    {
      std::lock_guard lock(mutex_);
      auto* record = slots_.get(id);
      if (!record) {
        return false;
      }
      retired = std::move(*record);
      if constexpr (std::is_base_of_v<publication_count, Record>)
        --retired->public_ids;
      slots_.erase(id);
    }
    // 析构可能触发依赖项的释放，不在表锁内执行。
    return true;
  }

private:
  mutable std::mutex mutex_;
  storage slots_;
};

} // namespace granit::gpu::detail
