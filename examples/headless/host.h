// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once
#include <cstdio>
#include <granit/gpu/device.h>
#include <source_location>
#include <stdexcept>
#include <thread>

namespace sample {
namespace gpu = granit::gpu;
inline void check(bool ok, std::source_location where = std::source_location::current()) {
  if (!ok)
    throw std::runtime_error(std::string(where.file_name()) + ":" + std::to_string(where.line()));
}

template <class R>
auto get(R result, std::source_location where = std::source_location::current()) {
  check(result.ok(), where);
  return std::move(result).value();
}

// 仅用于桌面命令行程序。浏览器需在每轮轮询后让出事件循环。
struct host {
  gpu::instance root;
  auto wait(auto poll) {
    for (;;) {
      root.poll();
      if (auto ready = poll())
        return get(std::move(*ready));
      std::this_thread::yield();
    }
  }
  void finish(auto poll) {
    while (!get(poll())) {
      root.poll();
      std::this_thread::yield();
    }
  }
  void submit(gpu::submit_receipt receipt) {
    // 示例只提交一次，任何拒绝或接纳不明都停止工作并排空。
    if (receipt.status != gpu::submit_status::accepted)
      std::fprintf(stderr, "submit status=%u issue=%u\n", unsigned(receipt.status),
                   unsigned(receipt.issue));
    check(receipt.status == gpu::submit_status::accepted && receipt.observer);
    wait([&] { return receipt.observer->status(); });
    check(receipt.download.has_value());
    auto result = wait([&] { return receipt.download->status(); });
    auto bytes = result.bytes.view();
    check(!bytes.empty());
    std::printf("read %zu bytes, first byte %u\n", bytes.size(),
                std::to_integer<unsigned>(bytes.front()));
  }
};

inline int run(auto render) {
  auto created = gpu::create_instance();
  if (created.failed())
    return 1;
  host h{std::move(created).value()};
  int code = 0;
  try {
    auto opening = h.root.request_device();
    auto device = h.wait([&] { return opening.try_take(); });
    render(h, device);
  } catch (const std::exception& e) {
    std::fprintf(stderr, "%s\n", e.what());
    code = 1;
  }
  h.root.request_close();
  while (!h.root.close_status().drained())
    h.root.poll();
  return h.root.close_status().error().ok() ? code : 1;
}
} // namespace sample
