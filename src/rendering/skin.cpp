// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include "../gpu/device_borrow.h"
#include <cmath>
#include <granit/rendering/skin.h>

namespace granit::rendering {
namespace {
constexpr std::size_t bytes = 256 * 64;
constexpr gpu::binding_layout field{0, gpu::binding_kind::uniform_buffer, gpu::shader_stage::vertex,
                                    bytes};
auto invalid() { return caors::unexpected{caors::error{caors::errc::invalid_argument}}; }
}
struct joint_palette::data {
  std::uint32_t count{};
  gpu::buffer buffer;
  gpu::bind_group_layout layout;
  gpu::bind_group group;
};
std::uint32_t joint_palette::size() const noexcept { return data_ ? data_->count : 0; }
gpu::bind_group_ref joint_palette::group() const noexcept {
  return data_ ? data_->group.ref() : gpu::bind_group_ref{};
}
gpu::bind_group_layout_ref joint_palette::layout() const noexcept {
  return data_ ? data_->layout.ref() : gpu::bind_group_layout_ref{};
}
struct palette_request::state {
  gpu::queue queue;
  std::shared_ptr<joint_palette::data> result = std::make_shared<joint_palette::data>();
  std::array<float, bytes / sizeof(float)> values{};
  gpu::buffer_request buffer;
  gpu::bind_group_layout_request layout;
  gpu::bind_group_request group;
  gpu::command_buffer commands;
  std::optional<gpu::submission> upload;
};
palette_request::palette_request(std::unique_ptr<state> s) : data_(std::move(s)) {}
palette_request::palette_request(palette_request&&) noexcept = default;
palette_request& palette_request::operator=(palette_request&&) noexcept = default;
palette_request::~palette_request() = default;
caors::result<palette_request>
palette_request::begin(const gpu::device& d, std::span<const caors::math::mat4_t<float>> matrices) {
  if (matrices.empty() || matrices.size() > 256)
    return invalid();
  try {
    auto s = std::make_unique<state>();
    s->queue = d.default_queue();
    if (s->queue.check(d, gpu::queue_operation::transfer).failed())
      return invalid();
    auto out = s->values.begin();
    for (auto& m : matrices) {
      for (unsigned c = 0; c < 4; ++c) {
        if (m[c][3] != (c == 3 ? 1.f : 0.f))
          return invalid();
        for (unsigned r = 0; r < 4; ++r) {
          if (!std::isfinite(m[c][r]))
            return invalid();
          *out++ = m[c][r];
        }
      }
    }
    s->result->count = static_cast<std::uint32_t>(matrices.size());
    s->buffer = d.request_buffer({bytes, gpu::buffer_usage::uniform | gpu::buffer_usage::copy_dst});
    s->layout = d.request_bind_group_layout({&field, 1});
    return palette_request(std::move(s));
  } catch (const std::bad_alloc&) {
    return caors::unexpected{caors::error{caors::errc::out_of_memory}};
  }
}
std::optional<caors::result<joint_palette>> palette_request::advance_async() {
  gpu::detail::device_borrow borrow(data_ ? data_->queue : gpu::queue{});
  return try_take(borrow.get());
}
void palette_request::watch(gpu::detail::notification& node, bool attach) noexcept {
  auto& s = *data_;
  auto* waiter = attach ? &node : nullptr;
  using gpu::detail::async_access;
  if (s.result->buffer.empty())
    async_access::attach(s.buffer, waiter);
  else if (s.result->layout.empty())
    async_access::attach(s.layout, waiter);
  else if (s.result->group.empty())
    async_access::attach(s.group, waiter);
  else
    async_access::watch_upload(s.queue, s.upload, node, attach);
}
std::optional<caors::result<joint_palette>> palette_request::try_take(const gpu::device& d) {
  if (!data_ || data_->queue.check(d, gpu::queue_operation::transfer).failed())
    return invalid();
  auto stop = [&](caors::error error) -> caors::result<joint_palette> {
    data_.reset();
    return caors::unexpected{error};
  };
  auto& s = *data_;
  auto& p = *s.result;
  if (p.buffer.empty()) {
    auto ready = s.buffer.try_take();
    if (!ready)
      return {};
    if (!*ready)
      return stop(ready->error().reason);
    p.buffer = std::move(*ready).value();
  }
  if (p.layout.empty()) {
    auto ready = s.layout.try_take();
    if (!ready)
      return {};
    if (!*ready)
      return stop(ready->error().reason);
    p.layout = std::move(*ready).value();
    gpu::binding entry{0, p.buffer.ref(), 0, bytes};
    s.group = d.request_bind_group(p.layout.ref(), {&entry, 1});
  }
  if (p.group.empty()) {
    auto ready = s.group.try_take();
    if (!ready)
      return {};
    if (!*ready)
      return stop(ready->error().reason);
    p.group = std::move(*ready).value();
    auto encoder = d.create_command_encoder();
    if (!encoder)
      return stop(encoder.error());
    // 提交按整个 uniform 绑定范围检查初始化，未引用的矩阵保持为零。
    auto uploaded = encoder->upload_buffer(p.buffer.ref(), 0, std::as_bytes(std::span(s.values)));
    if (!uploaded)
      return stop(uploaded.error());
    auto cmd = std::move(*encoder).finish();
    if (!cmd)
      return stop(cmd.error());
    s.commands = std::move(*cmd);
  }
  if (!s.upload) {
    auto sent = s.queue.submit(s.commands);
    if (sent.retry_after_poll())
      return {};
    if (!sent.accepted() || !sent.observer)
      return stop(sent.reason.failed() ? sent.reason : caors::error{caors::errc::backend_failure});
    s.upload = sent.observer;
  }
  auto done = s.upload->status();
  if (!done)
    return {};
  if (!*done)
    return stop(done->error());
  joint_palette result;
  result.data_ = std::move(s.result);
  data_.reset();
  return result;
}
} // namespace granit::rendering
