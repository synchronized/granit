// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once
#include "model.h"
#include <caors/platform/detection.h>
#include <optional>
#include <stdexcept>

#if CAORS_PLATFORM_WEB
#include <cstdlib>
#include <emscripten.h>
#else
#include <chrono>
#include <future>
#endif

namespace viewer {
#if CAORS_PLATFORM_WEB
// Worker 使用独立的 Wasm 内存。取消时终止它，回调不持有 C++ 对象地址。
// clang-format off
EM_JS(void, stop_decoder, (), {
  if (Module['decoder']) Module['decoder'].terminate();
  delete Module['decoder'];
});
EM_JS(int, start_decode, (const char* path, const unsigned char* data, unsigned size), {
  try {
    let worker = Module['decoder'];
    if (!worker) {
      worker = Module['decoder'] = new Worker('viewer_decoder.js');
      worker.onmessage = e => worker.result = e.data;
      worker.onerror = () => worker.result = null;
    }
    const bytes = size ? HEAPU8.slice(data, data + size) : FS.readFile(UTF8ToString(path));
    worker.result = undefined;
    worker.postMessage(bytes, [bytes.buffer]);
    return 1;
  } catch (e) { return 0; }
});
EM_JS(int, poll_decode, (unsigned* shape), {
  const worker = Module['decoder'];
  const result = worker.result;
  if (result === undefined) return 0;
  if (!result) return -1;
  const data = _malloc(result.bytes.length);
  if (!data) return -1;
  HEAPU8.set(result.bytes, data);
  HEAPU32[shape >> 2] = result.width;
  HEAPU32[(shape >> 2) + 1] = result.height;
  HEAPU32[(shape >> 2) + 2] = data;
  worker.result = undefined;
  return 1;
});
// clang-format on
#endif

// 每个查看器最多保留一张待上传的解码图。后台只接触 CPU 数据。
class decode_job {
#if CAORS_PLATFORM_WEB
public:
  ~decode_job() { stop_decoder(); }
  void start(const std::shared_ptr<image>& source) {
    if (!start_decode(source->path.c_str(), source->encoded.data(), source->encoded.size()))
      throw std::runtime_error("无法启动贴图解码");
  }
  std::optional<pixels> poll() {
    unsigned shape[3];
    auto status = poll_decode(shape);
    if (!status)
      return {};
    if (status < 0)
      throw std::runtime_error("无法解码模型贴图");
    return pixels{shape[0], shape[1], {reinterpret_cast<unsigned char*>(shape[2]), std::free}};
  }
#else
  std::future<pixels> work;

public:
  void start(const std::shared_ptr<image>& source) {
    work = std::async(std::launch::async, [source] { return decode(*source); });
  }
  std::optional<pixels> poll() {
    if (work.wait_for(std::chrono::seconds(0)) != std::future_status::ready)
      return {};
    return work.get();
  }
#endif
};
} // namespace viewer
