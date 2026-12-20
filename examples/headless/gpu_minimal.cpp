// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include "host.h"

int main() {
  using namespace sample;
  return run([](host& h, gpu::device& d) {
    const std::uint32_t number = 42;
    auto request = d.request_buffer(
        {sizeof(number), gpu::buffer_usage::copy_src | gpu::buffer_usage::copy_dst});
    auto buffer = h.wait([&] { return request.try_take(); });
    auto encoder = get(d.create_command_encoder());
    check(encoder.upload_buffer(buffer.ref(), 0, std::as_bytes(std::span{&number, 1})).ok());
    check(encoder.read_buffer(buffer.ref(), 0, sizeof(number)).ok());
    auto commands = get(std::move(encoder).finish());
    h.submit(d.default_queue().submit(commands));
  });
}
