// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include <caors/execution/manual_executor.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <granit/integrations/caors/gpu_async.h>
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

struct probe {
  caors::manual_executor render{8, 8};
  caors::async_runtime runtime;
  gpu::instance root = gpu::create_instance().value();
  granit::integration::gpu_async async{runtime.root_scope(), 3};
  using observer = caors::join_handle<caors::async_outcome<caors::result<void>>>;
  std::optional<observer> cancelled;
  std::optional<caors::join_handle<void>> task;
  bool closing{};

  caors::task<void> run() {
    auto opening = async.watch(root.request_device()).value();
    auto opened = co_await std::move(opening).observe();
    auto device = std::move(opened).value().value();
    const std::uint32_t number = 42;
    auto request = device.request_buffer(
        {sizeof(number), gpu::buffer_usage::copy_src | gpu::buffer_usage::copy_dst});
    auto operation = async.watch(std::move(request)).value();
    auto created = co_await std::move(operation).observe();
    auto buffer = std::move(created).value().value();
    auto encoder = device.create_command_encoder().value();
    check(encoder.upload_buffer(buffer.ref(), 0, std::as_bytes(std::span{&number, 1})).ok());
    check(encoder.read_buffer(buffer.ref(), 0, sizeof(number)).ok());
    auto commands = std::move(encoder).finish().value();
    auto receipt = device.default_queue().submit(commands);
    check(receipt.status == gpu::submit_status::accepted && receipt.observer && receipt.download);
    auto extra = async.watch(*receipt.observer).value();
    cancelled.emplace(
        runtime.root_scope().spawn(observe(std::move(extra)), caors::executor_ref{render}).value());
    auto done = async.watch(*receipt.observer).value();
    auto download = async.watch(*receipt.download).value();
    receipt.observer.reset();
    receipt.download.reset();
    async.close();
    auto submitted = co_await std::move(done).observe();
    check(submitted.value().ok());
    auto result = co_await std::move(download).observe();
    auto data = std::move(result).value().value();
    auto bytes = data.bytes.view();
    check(bytes.size() == sizeof(number) &&
          std::memcmp(bytes.data(), &number, sizeof(number)) == 0);
  }

  bool tick() {
    if (!task)
      task.emplace(runtime.root_scope().spawn(run(), caors::executor_ref{render}).value());
    root.poll();
    async.poll(1);
    render.poll();
    if (cancelled) {
      // 在下一次 GPU 推进前挂起并取消一个观察者，保留另一份观察和回读。
      check(render.poll() == 1);
      check(cancelled->request_cancel());
      check(render.poll() == 1);
      auto result = std::move(*cancelled).try_get();
      check(result.ok() && result->failed() &&
            result->error().code == caors::operation_errc::cancelled);
      cancelled.reset();
      runtime.close();
      check(!runtime.drained() && !async.empty());
    }
    if (!closing && task->ready()) {
      check(std::move(*task).try_get().ok());
      check(runtime.drained() && async.empty());
      root.request_close();
      closing = true;
    }
    if (closing && root.close_status().drained()) {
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
    granit::integration::gpu_async async{runtime.root_scope(), 1};
    auto operation = async.watch(gpu::device_request{}).value();
    auto denied = runtime.root_scope()
                      .spawn(observe(std::move(operation)), caors::executor_ref{full})
                      .value();
    check(full.poll() == 1);
    auto result = std::move(denied).try_get();
    check(result.ok() && result->failed() &&
          result->error().code == caors::operation_errc::no_permit);
    check(async.poll(1) == 1 && runtime.drained());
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
