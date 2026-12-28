// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include "reader.h"
#include <emscripten.h>
#include <stdexcept>

namespace examples::io {
namespace {
// 异步回调只持有 JS 对象。取消后即使旧请求迟到，也无法写入复用的 Wasm 地址。
// clang-format off
EM_JS(void, begin_read, (void* key, const char* path, size_t limit), {
  const reads = Module['viewerReads'] || (Module['viewerReads'] = new Map());
  const controller = new AbortController();
  const job = {controller, chunks: [], status: -1};
  reads.set(key, job);
  const name = UTF8ToString(path);
  job.timer = setTimeout(() => controller.abort(), 30000);
  (async () => {
    try {
      const parts = name.split('/').filter(Boolean);
      if (parts.includes('..')) throw Error();
      const url = './' + parts.map(encodeURIComponent).join('/');
      const response = await fetch(url, {signal: controller.signal, mode: 'same-origin'});
      if (!response.ok) throw Error();
      const stream = response.body.getReader();
      let length = 0;
      for (;;) {
        const {done, value} = await stream.read();
        if (done) break;
        length += value.length;
        if (length > limit) {
          job.status = -3;
          controller.abort();
          return;
        }
        job.chunks.push(value);
      }
      job.status = length;
    } catch (_) {
      job.status = -2;
      controller.abort();
    } finally {
      clearTimeout(job.timer);
    }
  })();
});
EM_JS(int, read_status, (void* key), {
  return Module['viewerReads'].get(key).status;
});
EM_JS(void, finish_read, (void* key, unsigned char* dst), {
  const reads = Module['viewerReads'];
  const job = reads.get(key);
  reads.delete(key);
  clearTimeout(job.timer);
  if (!dst) {
    job.controller.abort();
    return;
  }
  for (const chunk of job.chunks) {
    HEAPU8.set(chunk, dst);
    dst += chunk.length;
  }
});
// clang-format on
}
struct reader::state {
  bool pending{}, closed{};
};
reader::reader() : impl(std::make_unique<state>()) {}
reader::~reader() { drain(); }
void reader::read_all_async(const char* path, std::size_t limit) {
  if (impl->pending || impl->closed)
    throw std::logic_error("读取器已关闭或忙碌");
  if (limit > 0x7fffffff)
    throw std::length_error("读取上限过大");
  begin_read(impl.get(), path, limit);
  impl->pending = true;
}
std::optional<read_result> reader::try_take() {
  if (!impl->pending)
    return {};
  const int size = read_status(impl.get());
  if (size == -1)
    return {};
  if (size < 0) {
    finish_read(impl.get(), nullptr);
    impl->pending = false;
    return read_result{
        caors::unexpected{size == -3 ? read_error::too_large : read_error::unavailable}};
  }
  caors::byte_buffer bytes;
  bytes.reserve(static_cast<std::size_t>(size) + 1);
  bytes.resize_uninitialized(static_cast<std::size_t>(size));
  finish_read(impl.get(), reinterpret_cast<unsigned char*>(bytes.data()));
  impl->pending = false;
  return read_result{std::move(bytes)};
}
bool reader::drain() noexcept {
  impl->closed = true;
  if (impl->pending)
    finish_read(impl.get(), nullptr);
  impl->pending = false;
  return true;
}
} // namespace examples::io
