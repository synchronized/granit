// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once
#include <caors/core/byte_buffer.h>
#include <memory>
#include <optional>

namespace examples::io {
enum class read_error { unavailable, too_large };
using read_result = caors::result<caors::byte_buffer, read_error>;

// 宿主线程使用，每次只接受一个请求。路径在提交时复制，成功结果独占字节。
// 关闭后不再接收请求，宿主逐帧调用 drain 直到返回 true。
class reader {
  struct state;
  std::unique_ptr<state> impl;

public:
  reader();
  ~reader();
  void read_all_async(const char* path, std::size_t limit);
  std::optional<read_result> try_take();
  bool drain() noexcept;
};
} // namespace examples::io
