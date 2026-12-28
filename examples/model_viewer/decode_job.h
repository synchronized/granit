// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once
#include "decode_backend.h"
#include <cstring>
#include <optional>

namespace viewer {
struct decoded_image {
  unsigned width, height;
  caors::background::output storage;
  unsigned mip_mask, mip_us;
  auto pixels() const { return storage.view().subspan(sizeof(viewer_decoder::header)); }
};

class decode_job {
  decode_backend backend;
  std::shared_ptr<const image> pending;
  unsigned mip_mask{};
  bool running{}, closing{};

public:
  bool drain() noexcept {
    closing = true;
    pending.reset();
    return backend.drain();
  }
  void start(const std::shared_ptr<image>& source, unsigned mask = 0) {
    if (!source || pending || running || closing || mask > 7)
      throw std::logic_error("无效或重叠的贴图解码请求");
    mip_mask = mask;
    pending = source;
  }
  bool submitted() const { return running && !closing; }
  std::optional<decoded_image> poll() {
    if (closing)
      throw std::logic_error("解码器已关闭");
    if (pending) {
      if (backend.starting())
        return {};
      auto source = std::move(pending);
      backend.submit(*source, mip_mask);
      running = true;
      return {};
    }
    auto done = backend.receive();
    if (!done)
      return {};
    running = false;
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
