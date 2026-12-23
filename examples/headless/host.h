// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once
#include "../common/desktop_wait.h"
#include <thread>

namespace sample {
namespace gpu = granit::gpu;
using granit_examples::check;
using granit_examples::get;
using granit_examples::wait;

struct host {
  gpu::instance root;
  void pump() { root.poll(); }
  void pause() { std::this_thread::yield(); }

  void submit(gpu::submit_receipt receipt) {
    granit_examples::check_submit(receipt);
    wait(*this, *receipt.observer);
    check(receipt.download.has_value());
    auto result = wait(*this, *receipt.download);
    auto bytes = result.bytes.view();
    check(!bytes.empty());
    std::printf("read %zu bytes, first byte %u\n", bytes.size(),
                std::to_integer<unsigned>(bytes.front()));
  }
};

inline int run(auto render) {
  auto created = gpu::create_instance();
  if (created.failed()) {
    std::fprintf(stderr, "create_instance: %s\n", created.error().code().message().c_str());
    return 1;
  }
  host h{std::move(created).value()};
  int code = 0;
  try {
    auto device = wait(h, h.root.request_device());
    render(h, device);
  } catch (const std::exception& e) {
    std::fprintf(stderr, "%s\n", e.what());
    code = 1;
  }
  return granit_examples::drain(h) ? code : 1;
}
} // namespace sample
