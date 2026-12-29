// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include "host.h"

int main() {
  using namespace sample;
  return run([](gpu::device& d) -> caors::task<void> {
    const std::uint32_t number = 42;
    auto request = d.request_buffer(
        {sizeof(number), gpu::buffer_usage::copy_src | gpu::buffer_usage::copy_dst});
    auto buffer = completed(co_await std::move(request));
    auto encoder = get(d.create_command_encoder());
    check(encoder.upload_buffer(buffer.ref(), 0, std::as_bytes(std::span{&number, 1})).ok());
    check(encoder.read_buffer(buffer.ref(), 0, sizeof(number)).ok());
    auto commands = get(std::move(encoder).finish());
    co_await print_readback(d.default_queue().submit(commands));
  });
}
