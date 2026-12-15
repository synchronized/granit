// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once

#include "core/resource_table.h"

namespace granit::gpu::detail {

// 设备持有表，Owner 只负责撤销其中一个身份，不延长设备寿命。
// 同一 Owner 的移动、读取和释放由调用方串行化。
template <class Record> class resource_owner {
  using table = resource_table<Record>;
  using identity = typename table::ref;

public:
  resource_owner() noexcept = default;
  resource_owner(const resource_owner&) = delete;
  resource_owner& operator=(const resource_owner&) = delete;

  resource_owner(resource_owner&& other) noexcept
      : table_(std::move(other.table_)), id_(std::exchange(other.id_, {})) {}

  resource_owner& operator=(resource_owner&& other) noexcept {
    if (this != &other) {
      reset();
      table_ = std::move(other.table_);
      id_ = std::exchange(other.id_, {});
    }
    return *this;
  }

  ~resource_owner() { reset(); }

  [[nodiscard]] static resource_owner create(const std::shared_ptr<table>& device,
                                             std::shared_ptr<Record> record) {
    if (!device || !record) {
      return {};
    }
    return resource_owner(device, device->publish(std::move(record)));
  }

  [[nodiscard]] identity ref() const noexcept { return id_; }
  [[nodiscard]] bool empty() const noexcept { return id_ == identity{}; }

  void reset() noexcept {
    const auto old = std::exchange(id_, {});
    auto device = table_.lock();
    table_.reset();
    if (device) {
      device->release(old);
    }
  }

private:
  resource_owner(const std::shared_ptr<table>& device, identity id) noexcept
      : table_(device), id_(id) {}
  std::weak_ptr<table> table_;
  identity id_{};
};

} // namespace granit::gpu::detail
