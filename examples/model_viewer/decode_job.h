// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once
#include "model.h"
#include "viewer_decoder.h"
#include <cstring>
#include <stdexcept>
#if CAORS_PLATFORM_WEB
#include <fstream>
#include <stb_image.h>
#else
#include <caors/execution/thread_pool.h>
#include <thread>
#endif

namespace viewer {
// 只允许跳过单张图片的数据错误。调度、内存和模块协议错误仍终止会话。
struct image_error : std::runtime_error {
  using std::runtime_error::runtime_error;
};

struct decoded_image {
  unsigned width, height;
  caors::background::output storage;
  unsigned mip_mask, mip_us;
  auto pixels() const { return storage.view().subspan(sizeof(viewer_decoder::header)); }
};

class decode_job {
  using service = caors::background::module_service<viewer_decoder::module>;
  // 预算是单请求上限，实际像素由 stb 按尺寸分配。
  static constexpr std::size_t budget = 1536u << 20;
#if CAORS_PLATFORM_WEB
  service worker{caors::background::web_backend{.timeout_ms = 30000}, budget};
#else
  caors::thread_pool pool{{.worker_count = 1, .queue_capacity = 1}};
  service worker{caors::background::native_backend{caors::executor_ref{pool}}, budget};
#endif
  std::shared_ptr<const image> pending;
  unsigned mip_mask{};

  void submit() {
    const auto mask_byte = static_cast<std::byte>(mip_mask);
    caors::byte_buffer input;
    caors::background::limits cap{viewer_decoder::max_output, 256u << 20};
    if (pending->path.empty()) {
      if (pending->encoded.size() >= viewer_decoder::decode.max_input)
        throw image_error("内嵌贴图过大");
      input.reserve(pending->encoded.size() + 1);
      input.append(std::as_bytes(std::span(pending->encoded)));
    } else {
#if CAORS_PLATFORM_WEB
      // 文件只预载到主模块的虚拟文件系统。
      std::ifstream stream(pending->path.c_str(), std::ios::binary | std::ios::ate);
      const auto length = static_cast<std::streamoff>(stream.tellg());
      if (length <= 0 || length >= static_cast<std::streamoff>(viewer_decoder::decode.max_input))
        throw image_error("无效的贴图文件大小");
      input.reserve(static_cast<std::size_t>(length) + 1);
      input.resize_uninitialized(static_cast<std::size_t>(length));
      stream.seekg(0);
      if (!stream.read(reinterpret_cast<char*>(input.data()), static_cast<std::streamsize>(length)))
        throw image_error("无法读取模型贴图");
#else
      input.append(std::as_bytes(std::span(pending->path.c_str(), pending->path.size() + 1)));
      input.append(std::as_bytes(std::span(&mask_byte, 1)));
      if (!worker.try_submit<viewer_decoder::file>(input, cap))
        throw std::runtime_error("无法提交贴图文件");
      return;
#endif
    }
#if CAORS_PLATFORM_WEB
    // Web 宿主按上限预留接收区。只读取文件头，完整解码仍由 Worker 执行。
    int w{}, h{};
    if (input.empty() ||
        !stbi_info_from_memory(reinterpret_cast<const unsigned char*>(input.data()),
                               static_cast<int>(input.size()), &w, &h, nullptr))
      throw image_error("无法读取贴图尺寸");
    const viewer_decoder::shape shape{static_cast<unsigned>(w), static_cast<unsigned>(h)};
    if (!shape.valid())
      throw image_error("贴图尺寸超出限制");
    cap.output = sizeof(viewer_decoder::header) + shape.payload(mip_mask);
#endif
    input.append(std::as_bytes(std::span(&mask_byte, 1)));
    if (!worker.try_submit<viewer_decoder::decode>(input, cap))
      throw std::runtime_error("无法提交贴图数据");
  }

public:
  ~decode_job() {
    worker.close();
#if CAORS_PLATFORM_WEB
    // Web 关闭同步终止 Worker，一次轮询结算取消，不能阻塞事件循环。
    worker.poll();
#else
    while (!worker.drained()) {
      worker.poll();
      std::this_thread::yield();
    }
#endif
  }
  void start(const std::shared_ptr<image>& source, unsigned mask = 0) {
    mip_mask = mask;
    pending = source;
  }
  bool submitted() const { return !pending; }
  std::optional<decoded_image> poll() {
    worker.poll();
    if (pending) {
      if (worker.status() == caors::background::service_status::starting)
        return {};
      submit();
      pending.reset();
      return {};
    }
    auto done = worker.try_receive();
    if (!done)
      return {};
    if (!done->value) {
      const auto& error = done->value.error();
      if (error.code == caors::background::compute_errc::operation_failed &&
          (error.domain == viewer_decoder::decode_failed ||
           error.domain == viewer_decoder::invalid_shape))
        throw image_error("无法解码模型贴图");
      throw std::runtime_error("贴图后台任务失败");
    }
    auto bytes = done->value->view();
    viewer_decoder::header info{};
    if (bytes.size() < sizeof(info))
      throw std::runtime_error("贴图头部不完整");
    std::memcpy(&info, bytes.data(), sizeof(info));
    auto shape = info.dimensions;
    if (!shape.valid() || bytes.size() - sizeof(info) != shape.payload(mip_mask))
      throw std::runtime_error("贴图尺寸与数据不符");
    return decoded_image{shape.width, shape.height, std::move(*done->value), mip_mask, info.mip_us};
  }
};
} // namespace viewer
