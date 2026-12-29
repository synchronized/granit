// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once
#include <granit/gpu/device.h>
#include <source_location>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <utility>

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
} // namespace granit_examples
