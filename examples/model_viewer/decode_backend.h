// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once
#include "viewer_decoder.h"
#include <caors/containers/string.h>
#include <caors/platform/detection.h>
#include <optional>
#include <stdexcept>
#if CAORS_PLATFORM_WEB
#include <stb_image.h>
#else
#include <caors/execution/thread_pool.h>
#endif

namespace viewer {
// 只允许跳过单张图片的数据错误。调度、内存和模块协议错误仍终止会话。
struct image_error : std::runtime_error {
  using std::runtime_error::runtime_error;
};

// 执行环境由示例宿主决定。服务先于借用的线程池销毁。
class decode_backend {
  using service = caors::background::module_service<viewer_decoder::module>;
  static constexpr std::size_t budget = 1536u << 20;
#if CAORS_PLATFORM_WEB
  service worker{caors::background::web_backend{.timeout_ms = 30000}, budget};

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

public:
  bool starting() const { return worker.status() == caors::background::service_status::starting; }
  void submit(caors::byte_buffer& input, unsigned mask) {
    if (input.empty() || input.size() >= viewer_decoder::decode.max_input)
      throw image_error("无效的贴图大小");
    const auto output = output_size(input, mask);
    const auto tail = static_cast<std::byte>(mask);
    input.append(std::as_bytes(std::span(&tail, 1)));
    if (!worker.try_submit<viewer_decoder::decode>(input, {output, 256u << 20}))
      throw std::runtime_error("无法提交贴图数据");
  }

  template <const auto& Op>
  void compute(caors::byte_buffer& input, std::size_t limit = Op.max_output) {
    if (!worker.try_submit<Op>(input, {limit, 256u << 20}))
      throw std::runtime_error("无法提交资源计算");
  }
  auto receive() {
    worker.poll();
    return worker.try_receive();
  }
  std::optional<caors::background::output> result() {
    auto done = receive();
    if (!done)
      return {};
    if (!done->value)
      throw std::runtime_error("后台资源计算失败");
    return std::move(*done->value);
  }
  static std::span<const std::byte> payload(const caors::background::output& result) {
    auto bytes = result.view();
    if (bytes.empty())
      throw std::runtime_error("后台计算结果为空");
    if (bytes.front() != std::byte{}) {
      caors::string reason(reinterpret_cast<const char*>(bytes.data() + 1), bytes.size() - 1);
      throw std::runtime_error(reason.c_str());
    }
    return bytes.subspan(1);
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
