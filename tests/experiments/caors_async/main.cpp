// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include <caors/async/completion.h>
#include <caors/execution/manual_executor.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <granit/gpu/device.h>
#include <optional>
#include <source_location>
#ifdef __EMSCRIPTEN__
#include <emscripten.h>
#else
#include <thread>
#endif

namespace {
namespace gpu = granit::gpu;

void check(bool ok, std::source_location where = std::source_location::current()) {
  if (!ok) {
    std::fprintf(stderr, "async probe failed at %u\n", unsigned(where.line()));
    std::abort();
  }
}

template <class T>
caors::task<caors::async_outcome<T>> observe(caors::unique_operation<T> operation) {
  co_return co_await std::move(operation).observe();
}

// 单消费者。宿主持有生产端，协程退出不影响 GPU 操作的寿命。
template <class T> struct bridge {
  caors::unique_completion_pair<T> pair;
  caors::join_handle<caors::async_outcome<T>> waiter;

  bridge(caors::async_runtime& runtime, caors::manual_executor& render)
      : pair(caors::make_unique_completion<T>(runtime).value()),
        waiter(runtime.root_scope()
                   .spawn(observe(std::move(pair.second)), caors::executor_ref{render})
                   .value()) {
    check(render.poll() == 1);
  }

  void expect_error(caors::operation_errc code) {
    auto result = std::move(waiter).try_get();
    check(result.ok() && result->failed() && result->error().code == code);
  }

  T deliver(T value, caors::manual_executor& render) {
    check(pair.first.try_set_value(std::move(value)));
    check(!waiter.ready());
    check(render.poll() == 1);
    return std::move(waiter).try_get().value().value();
  }
};

struct probe {
  caors::manual_executor render{8, 8};
  caors::async_runtime runtime;
  gpu::instance root = gpu::create_instance().value();
  gpu::device_request opening = root.request_device();
  bridge<caors::result<gpu::device, gpu::request_error>> device_ready{runtime, render};
  std::optional<gpu::device> device;
  std::optional<gpu::buffer_request> request;
  std::optional<gpu::submit_receipt> receipt;
  std::optional<bridge<caors::result<void>>> submitted;
  std::optional<bridge<caors::result<gpu::readback_data>>> download;
  static constexpr std::uint32_t number = 42;

  void submit(gpu::buffer buffer) {
    auto encoder = device->create_command_encoder().value();
    check(encoder.upload_buffer(buffer.ref(), 0, std::as_bytes(std::span{&number, 1})).ok());
    check(encoder.read_buffer(buffer.ref(), 0, sizeof(number)).ok());
    auto commands = std::move(encoder).finish().value();
    receipt.emplace(device->default_queue().submit(commands));
    check(receipt->status == gpu::submit_status::accepted && receipt->observer &&
          receipt->download);
    submitted.emplace(runtime, render);
    download.emplace(runtime, render);
    check(submitted->waiter.request_cancel());
    check(render.poll() == 1);
    submitted->expect_error(caors::operation_errc::cancelled);
    runtime.close();
    check(caors::make_unique_completion<void>(runtime).error() == caors::submit_error::closed);
  }

  bool tick() {
    root.poll();
    if (!device) {
      if (auto result = opening.try_take()) {
        device.emplace(device_ready.deliver(std::move(*result), render).value());
        // 重复取值是设备请求的错误，等待机制本身仍成功。
        bridge<caors::result<gpu::device, gpu::request_error>> duplicate{runtime, render};
        auto failure = duplicate.deliver(opening.try_take().value(), render);
        check(failure.failed() && failure.error().issue == gpu::request_issue::already_taken);
        request.emplace(device->request_buffer(
            {sizeof(number), gpu::buffer_usage::copy_src | gpu::buffer_usage::copy_dst}));
      }
    } else if (!receipt) {
      if (auto result = request->try_take())
        submit(std::move(*result).value());
    } else if (submitted || download) {
      if (download) {
        if (auto result = receipt->download->status()) {
          auto data = download->deliver(std::move(*result), render).value();
          auto bytes = data.bytes.view();
          check(bytes.size() == sizeof(number) &&
                std::memcmp(bytes.data(), &number, sizeof(number)) == 0);
          download.reset();
        }
      }
      if (submitted) {
        check(!runtime.drained());
        if (auto result = receipt->observer->status()) {
          check(result->ok() && submitted->pair.first.try_set_value(std::move(*result)));
          submitted.reset();
        }
      }
      if (!submitted && !download) {
        check(runtime.drained() && render.poll() == 0);
        root.request_close();
      }
    } else if (root.close_status().drained()) {
      check(root.close_status().error().ok());
      render.close();
      std::puts("async-gpu-ok");
      return true;
    }
    return false;
  }
};
} // namespace

int main() {
  {
    caors::async_runtime runtime;
    caors::manual_executor full{1, 0};
    bridge<int> denied{runtime, full};
    denied.expect_error(caors::operation_errc::no_permit);
    check(denied.pair.first.try_set_cancelled() && runtime.drained());
    full.close();
  }
  static probe app;
#ifdef __EMSCRIPTEN__
  emscripten_set_main_loop(
      [] {
        if (app.tick())
          emscripten_cancel_main_loop();
      },
      0, true);
#else
  while (!app.tick())
    std::this_thread::yield();
#endif
}
