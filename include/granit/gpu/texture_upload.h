// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once
#include <granit/gpu/device.h>

namespace granit::gpu {
/** 一个完整子资源。布局相对于所给字节区间，层级可乱序提供。 */
struct texture_upload_source {
  std::uint32_t mip{}, layer{};
  data_layout layout{};
  caors::shared_byte_buffer bytes;
};
/** 借用版本。等待期间必须保持字节有效且不可变。 */
struct borrowed_texture_upload_source {
  std::uint32_t mip{}, layer{};
  data_layout layout{};
  std::span<const std::byte> bytes;
};

/** 设备线程串行推进。独占新纹理，默认等待全部提交完成。移动转移请求。 */
class texture_upload_request {
  struct state;
  std::unique_ptr<state> data_;
  explicit texture_upload_request(std::unique_ptr<state>) noexcept;
  friend struct detail::compound_async;
  GRANIT_GPU_API void watch(detail::notification&, bool) noexcept;
  GRANIT_GPU_API std::optional<caors::result<texture>> advance_async();
  std::optional<caors::result<queued<texture>>> advance(const device&, bool wait_for_upload);
  GRANIT_GPU_API std::optional<caors::result<queued<texture>>> advance_queued_async();
  caors::result<bool> record(const device&);

public:
  GRANIT_GPU_API texture_upload_request(texture_upload_request&&) noexcept;
  GRANIT_GPU_API texture_upload_request& operator=(texture_upload_request&&) noexcept;
  GRANIT_GPU_API ~texture_upload_request();
  /** 每层每级恰好一次，须有 copy_dst。复制描述并共享源，返回后可释放输入。 */
  [[nodiscard]] static GRANIT_GPU_API caors::result<texture_upload_request>
  begin(const device&, texture_desc, std::span<const texture_upload_source>);
  /** 复制描述，借用字节至终态、取消返回或析构。移交协程后须等待协程释放请求。 */
  [[nodiscard]] static GRANIT_GPU_API caors::result<texture_upload_request>
  begin_borrowed(const device&, texture_desc, std::span<const borrowed_texture_upload_source>);
  /** 空表示等待宿主推进。传错设备不消费请求。终态只可领取一次。 */
  [[nodiscard]] GRANIT_GPU_API std::optional<caors::result<texture>> try_take(const device&);
  /** 默认队列接纳最终上传后交付，与 try_take 共享一次消费权。见 gpu::queued。 */
  [[nodiscard]] GRANIT_GPU_API std::optional<caors::result<queued<texture>>>
  try_take_queued(const device&);
  /** 幂等。立即停止使用源，不撤回已接纳的工作。 */
  GRANIT_GPU_API void cancel() noexcept;
};
} // namespace granit::gpu
