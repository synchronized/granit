// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once
#include "../common/application.h"
#include <cstdio>
#include <thread>

namespace sample {
namespace gpu = granit::gpu;
using granit_examples::check;
using granit_examples::completed;
using granit_examples::get;
using granit_examples::next_tick;

inline caors::task<void> print_readback(gpu::submit_receipt receipt) {
  granit_examples::check_submit(receipt);
  check(receipt.download.has_value());
  completed(co_await std::move(*receipt.observer));
  auto result = completed(co_await std::move(*receipt.download));
  auto bytes = result.bytes.view();
  check(!bytes.empty());
  std::printf("read %zu bytes, first byte %u\n", bytes.size(),
              std::to_integer<unsigned>(bytes.front()));
}

using render_task = caors::task<void> (*)(gpu::device&);

inline caors::task<void> start(gpu::instance& root, render_task render) {
  auto device = completed(co_await root.request_device());
  co_await render(device);
}

inline int run(render_task render) {
  try {
    auto root = get(gpu::create_instance());
    granit_examples::application app(root, start(root, render));
    while (!app.tick())
      std::this_thread::yield();
    return 0;
  } catch (const granit_examples::stopped&) {
    std::fputs("headless task cancelled\n", stderr);
  } catch (const std::exception& e) {
    std::fprintf(stderr, "%s\n", e.what());
  }
  return 1;
}
} // namespace sample
