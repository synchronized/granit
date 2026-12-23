// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once
#include <cstdio>
#include <granit/gpu/device.h>
#include <source_location>
#include <stdexcept>
#include <string>
#include <type_traits>

namespace granit_examples {
namespace gpu = granit::gpu;

inline void check(bool ok, std::source_location where = std::source_location::current()) {
  if (!ok)
    throw std::runtime_error(std::string(where.file_name()) + ":" + std::to_string(where.line()));
}

template <class E> [[noreturn]] void fail(const E& error, std::source_location where) {
  auto message = std::string(where.file_name()) + ":" + std::to_string(where.line());
  char buffer[256];
  if constexpr (requires { error.format_fault(buffer); })
    message.append(" ").append(error.format_fault(buffer));
  else if constexpr (std::is_same_v<E, caors::error>)
    message += " " + error.code().message();
  else if constexpr (std::is_enum_v<E>)
    message += " issue=" + std::to_string(static_cast<int>(error));
  else if constexpr (requires { static_cast<int>(error.code); })
    message += " code=" + std::to_string(static_cast<int>(error.code));
  throw std::runtime_error(message);
}

template <class R>
auto get(R result, std::source_location where = std::source_location::current()) {
  if (result.failed())
    fail(result.error(), where);
  return std::move(result).value();
}

inline void check_submit(const gpu::submit_receipt& receipt,
                         std::source_location where = std::source_location::current()) {
  if (!receipt.accepted())
    fail(receipt, where);
  check(receipt.observer.has_value(), where);
}

// 仅供桌面示例使用。由宿主决定事件处理、退出和让出策略，浏览器必须返回事件循环。
template <class Host, class Operation>
auto wait(Host& host, Operation&& op,
          std::source_location where = std::source_location::current()) {
  auto inspect = [&] {
    if constexpr (requires { op.try_take(); })
      return op.try_take();
    else if constexpr (requires { op.status(); })
      return op.status();
    else
      return op();
  };
  for (;;) {
    host.pump();
    auto ready = inspect();
    // 图执行等分步操作返回 result<bool>，其余操作返回 optional<result<T>>。
    if constexpr (requires { ready.ok(); }) {
      static_assert(std::is_same_v<typename decltype(ready)::value_type, bool>);
      if (get(std::move(ready), where))
        return;
    } else if (ready) {
      return get(std::move(*ready), where);
    }
    host.pause();
  }
}

// 退出后只推进排空，避免再次处理退出事件导致清理中断。
template <class Host> bool drain(Host& host) {
  auto& root = host.root;
  root.request_close();
  while (!root.close_status().drained()) {
    root.poll();
    if (!root.close_status().drained())
      host.pause();
  }
  auto closed = root.close_status();
  if (closed.error().ok())
    return true;
  char buffer[256];
  auto report = closed.format_fault(buffer);
  std::fprintf(stderr, "close code=%d %.*s\n", closed.error().code().value(),
               static_cast<int>(report.size()), report.empty() ? "" : report.data());
  return false;
}
} // namespace granit_examples
