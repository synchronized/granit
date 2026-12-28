// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once
#include "model.h"
#include "viewer_decoder.h"
#include <caors/platform/detection.h>
#include <stdexcept>
#if CAORS_PLATFORM_WEB
#include <fstream>
#include <stb_image.h>
#else
#include <caors/execution/thread_pool.h>
#endif

namespace viewer {
// 只允许跳过单张图片的数据错误。调度、内存和模块协议错误仍终止会话。
struct image_error : std::runtime_error {
  using std::runtime_error::runtime_error;
};

// 执行环境和文件可见性由示例宿主决定。服务先于借用的线程池销毁。
class decode_backend {
  using service = caors::background::module_service<viewer_decoder::module>;
  static constexpr std::size_t budget = 1536u << 20;
#if CAORS_PLATFORM_WEB
  service worker{caors::background::web_backend{.timeout_ms = 30000}, budget};

  static void read_file(const image& source, caors::byte_buffer& input) {
    // 文件只预载到主模块的虚拟文件系统。
    std::ifstream stream(source.path.c_str(), std::ios::binary | std::ios::ate);
    const auto length = static_cast<std::streamoff>(stream.tellg());
    if (length <= 0 || length >= static_cast<std::streamoff>(viewer_decoder::decode.max_input))
      throw image_error("无效的贴图文件大小");
    input.reserve(static_cast<std::size_t>(length) + 1);
    input.resize_uninitialized(static_cast<std::size_t>(length));
    stream.seekg(0);
    if (!stream.read(reinterpret_cast<char*>(input.data()), static_cast<std::streamsize>(length)))
      throw image_error("无法读取模型贴图");
  }

  static std::size_t output_size(const caors::byte_buffer& input, unsigned mip_mask) {
    // Web 宿主按上限预留接收区。只读取文件头，完整解码仍由 Worker 执行。
    int w{}, h{};
    if (input.empty() ||
        !stbi_info_from_memory(reinterpret_cast<const unsigned char*>(input.data()),
                               static_cast<int>(input.size()), &w, &h, nullptr))
      throw image_error("无法读取贴图尺寸");
    const viewer_decoder::shape shape{static_cast<unsigned>(w), static_cast<unsigned>(h)};
    if (!shape.valid())
      throw image_error("贴图尺寸超出限制");
    return sizeof(viewer_decoder::header) + shape.payload(mip_mask);
  }
#else
  static std::size_t output_size(const caors::byte_buffer&, unsigned) {
    // 桌面服务按实际返回尺寸接收，提交时仅声明上限。
    return viewer_decoder::max_output;
  }
  caors::thread_pool pool{{.worker_count = 1, .queue_capacity = 1}};
  service worker{caors::background::native_backend{caors::executor_ref{pool}}, budget};
#endif

  template <const auto& Operation>
  void dispatch(caors::byte_buffer& input, unsigned mask, std::size_t output) {
    const auto tail = static_cast<std::byte>(mask);
    input.append(std::as_bytes(std::span(&tail, 1)));
    if (!worker.try_submit<Operation>(input, {output, 256u << 20}))
      throw std::runtime_error("无法提交贴图数据");
  }

public:
  bool starting() const { return worker.status() == caors::background::service_status::starting; }
  void submit(const image& source, unsigned mask) {
    caors::byte_buffer input;
    if (source.path.empty()) {
      if (source.encoded.empty() || source.encoded.size() >= viewer_decoder::decode.max_input)
        throw image_error("无效的内嵌贴图大小");
      input.reserve(source.encoded.size() + 1);
      input.append(std::as_bytes(std::span(source.encoded)));
    } else {
#if CAORS_PLATFORM_WEB
      read_file(source, input);
#else
      // 桌面直接发送路径，让后台线程负责文件 I/O。
      input.append(std::as_bytes(std::span(source.path.c_str(), source.path.size() + 1)));
      return dispatch<viewer_decoder::file>(input, mask, viewer_decoder::max_output);
#endif
    }
    dispatch<viewer_decoder::decode>(input, mask, output_size(input, mask));
  }
  auto receive() {
    worker.poll();
    return worker.try_receive();
  }
  bool drain() noexcept {
    worker.close();
    worker.poll();
    return worker.drained();
  }
  ~decode_backend() {
    if (drain())
      return;
#if !CAORS_PLATFORM_WEB
    // 独立调用方异常离开时兜底。正常退出由宿主分轮排空。
    (void)pool.join();
    worker.poll();
#endif
  }
};
} // namespace viewer
