// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include "reader.h"
#include <atomic>
#include <caors/containers/string.h>
#include <caors/execution/thread_pool.h>
#include <exception>
#include <fstream>
#include <stdexcept>

namespace examples::io {
struct reader::state {
  caors::thread_pool pool{{.worker_count = 1, .queue_capacity = 1}};
  caors::string path;
  std::size_t limit{};
  std::atomic_bool closed{}, ready{};
  bool pending{};
  std::optional<read_result> result;
  std::exception_ptr failure;

  read_result read() const {
    std::ifstream file(path.c_str(), std::ios::binary | std::ios::ate);
    auto length = static_cast<std::streamoff>(file.tellg());
    if (length < 0 || !file.seekg(0))
      return caors::unexpected{read_error::unavailable};
    if (static_cast<std::uintmax_t>(length) > limit)
      return caors::unexpected{read_error::too_large};
    caors::byte_buffer bytes;
    const auto size = static_cast<std::size_t>(length);
    bytes.reserve(size + 1);
    bytes.resize_uninitialized(size);
    for (std::size_t pos = 0; pos < size;) {
      auto count = std::min<std::size_t>(size - pos, 64 * 1024);
      if (closed || !file.read(reinterpret_cast<char*>(bytes.data() + pos),
                               static_cast<std::streamsize>(count)))
        return caors::unexpected{read_error::unavailable};
      pos += count;
    }
    return bytes;
  }
};

reader::reader() : impl(std::make_unique<state>()) {}
reader::~reader() {
  drain();
  (void)impl->pool.join();
}
void reader::read_all_async(const char* path, std::size_t limit) {
  auto& s = *impl;
  if (s.pending || s.closed)
    throw std::logic_error("读取器已关闭或忙碌");
  s.path = path;
  s.limit = limit;
  s.ready = false;
  if (!s.pool.try_post(caors::work_item{[&s]() noexcept {
        try {
          s.result.emplace(s.read());
        } catch (...) {
          s.failure = std::current_exception();
        }
        // 结果及异常只在发布完成标记后由宿主访问。
        s.ready = true;
      }}))
    throw std::runtime_error("无法提交文件读取");
  s.pending = true;
}
std::optional<read_result> reader::try_take() {
  auto& s = *impl;
  if (s.closed || !s.pending || !s.ready)
    return {};
  s.pending = false;
  if (s.failure)
    std::rethrow_exception(std::exchange(s.failure, {}));
  return std::exchange(s.result, {});
}
bool reader::drain() noexcept {
  if (!impl->closed.exchange(true))
    impl->pool.close();
  return !impl->pending || impl->ready;
}
} // namespace examples::io
