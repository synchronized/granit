// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once
#include "../../shared/resource_shape.h"
#include <mutex>

namespace granit::gpu::detail {
struct memory_account {
  std::mutex lock;
  allocation_stats stats{};
  std::uint64_t limit{UINT64_MAX};

  allocation_stats snapshot() noexcept {
    std::lock_guard guard(lock);
    return stats;
  }
};

// 内嵌在原生分配基类。派生析构先释放后端对象，随后才归还额度。
struct allocation_charge {
  memory_account* owner{};
  std::uint64_t bytes{}, logical{}, flights{};
  allocation_charge() = default;
  allocation_charge(const allocation_charge&) = delete;
  allocation_charge& operator=(const allocation_charge&) = delete;

  bool reserve(memory_account& account, std::uint64_t size, std::uint64_t payload,
               std::uint64_t* available = nullptr) noexcept {
    std::lock_guard guard(account.lock);
    auto& s = account.stats;
    if (available)
      *available = account.limit - s.backing;
    if (owner || size > account.limit - s.backing || payload > UINT64_MAX - s.logical)
      return false;
    s.backing += size;
    s.logical += payload;
    owner = &account;
    bytes = size;
    logical = payload;
    return true;
  }

  void flight(bool entering) noexcept {
    if (!owner)
      return;
    std::lock_guard guard(owner->lock);
    if (entering) {
      if (!flights++)
        owner->stats.in_flight += bytes;
    } else if (!--flights)
      owner->stats.in_flight -= bytes;
  }

  ~allocation_charge() {
    if (owner) {
      std::lock_guard guard(owner->lock);
      owner->stats.backing -= bytes;
      owner->stats.logical -= logical;
    }
  }
};
}
