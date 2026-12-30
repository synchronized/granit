// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include "../gpu/device_borrow.h"
#include <cmath>
#include <granit/rendering/skin.h>

namespace granit::rendering {
namespace {
using columns = std::array<float, 12>;
static_assert(sizeof(columns) == 48);
constexpr gpu::binding_layout field{0, gpu::binding_kind::read_only_storage,
                                    gpu::shader_stage::vertex, sizeof(columns)};
struct palette_storage {
  gpu::buffer buffer;
  gpu::bind_group_layout layout;
};
auto invalid() { return caors::unexpected{caors::error{caors::errc::invalid_argument}}; }
}
struct joint_palette::data {
  std::uint32_t count{};
  std::shared_ptr<const palette_storage> storage;
  gpu::bind_group group;
};
std::uint32_t joint_palette::size() const noexcept { return data_ ? data_->count : 0; }
gpu::bind_group_ref joint_palette::group() const noexcept {
  return data_ ? data_->group.ref() : gpu::bind_group_ref{};
}
gpu::bind_group_layout_ref joint_palette::layout() const noexcept {
  return data_ ? data_->storage->layout.ref() : gpu::bind_group_layout_ref{};
}
struct palette_batch_request::state {
  struct item {
    std::shared_ptr<joint_palette::data> pose;
    std::uint64_t offset{};
    gpu::bind_group_request group;
  };
  gpu::queue queue;
  std::shared_ptr<palette_storage> storage = std::make_shared<palette_storage>();
  caors::vector<columns> values;
  caors::vector<item> items;
  caors::vector<joint_palette> results;
  std::size_t current{};
  gpu::buffer_request buffer;
  gpu::bind_group_layout_request layout;
  gpu::command_buffer commands;
  std::optional<gpu::submission> upload;
};
palette_batch_request::palette_batch_request(std::unique_ptr<state> s) : data_(std::move(s)) {}
palette_batch_request::palette_batch_request(palette_batch_request&&) noexcept = default;
palette_batch_request& palette_batch_request::operator=(palette_batch_request&&) noexcept = default;
palette_batch_request::~palette_batch_request() = default;

caors::result<palette_batch_request>
palette_batch_request::begin(const gpu::device& d, std::span<const palette_matrices> poses) {
  if (poses.empty())
    return invalid();
  try {
    auto s = std::make_unique<state>();
    s->queue = d.default_queue();
    if (s->queue.check(d, gpu::queue_operation::transfer).failed())
      return invalid();
    const auto caps = d.binding_limits();
    const auto alignment = caps.storage_offset_alignment;
    const auto limit = d.limits().max_buffer_size;
    std::uint64_t bytes = 0;
    std::size_t count = 0;
    for (auto matrices : poses) {
      if (matrices.empty() || matrices.size() > 256)
        return invalid();
      const auto size = matrices.size() * sizeof(columns);
      const auto padding = alignment ? (alignment - bytes % alignment) % alignment : 0;
      if (!alignment || size > caps.max_storage_binding_size || padding > limit - bytes ||
          size > limit - bytes - padding || matrices.size() > SIZE_MAX / sizeof(columns) - count)
        return caors::unexpected{caors::error{caors::errc::unsupported}};
      bytes += padding;
      auto pose = std::make_shared<joint_palette::data>();
      pose->count = static_cast<std::uint32_t>(matrices.size());
      pose->storage = s->storage;
      s->items.push_back({std::move(pose), bytes, {}});
      bytes += size;
      count += matrices.size();
    }
    s->results.resize(poses.size());
    s->values.reserve(count);
    for (auto matrices : poses) {
      for (const auto& m : matrices) {
        if (m[3][3] != 1.f)
          return invalid();
        // 仿射末行固定为 (0, 0, 0, 1)，将平移分量放入前三列各自的 w。
        columns value;
        for (unsigned c = 0; c < 3; ++c) {
          if (m[c][3] != 0.f || !std::isfinite(m[3][c]))
            return invalid();
          for (unsigned r = 0; r < 3; ++r) {
            if (!std::isfinite(m[c][r]))
              return invalid();
            value[4 * c + r] = m[c][r];
          }
          value[4 * c + 3] = m[3][c];
        }
        s->values.push_back(value);
      }
    }
    s->buffer = d.request_buffer({bytes, gpu::buffer_usage::storage | gpu::buffer_usage::copy_dst});
    s->layout = d.request_bind_group_layout({&field, 1});
    return palette_batch_request(std::move(s));
  } catch (const std::bad_alloc&) {
    return caors::unexpected{caors::error{caors::errc::out_of_memory}};
  }
}
std::optional<caors::result<caors::vector<joint_palette>>> palette_batch_request::advance_async() {
  gpu::detail::device_borrow borrow(data_ ? data_->queue : gpu::queue{});
  return try_take(borrow.get());
}
void palette_batch_request::watch(gpu::detail::notification& node, bool attach) noexcept {
  auto& s = *data_;
  auto* waiter = attach ? &node : nullptr;
  using gpu::detail::async_access;
  if (s.storage->buffer.empty())
    async_access::attach(s.buffer, waiter);
  else if (s.storage->layout.empty())
    async_access::attach(s.layout, waiter);
  else if (s.current < s.items.size())
    async_access::attach(s.items[s.current].group, waiter);
  else
    async_access::watch_upload(s.queue, s.upload, node, attach);
}
std::optional<caors::result<caors::vector<joint_palette>>>
palette_batch_request::try_take(const gpu::device& d) {
  if (!data_ || data_->queue.check(d, gpu::queue_operation::transfer).failed())
    return invalid();
  auto stop = [&](caors::error error) -> caors::result<caors::vector<joint_palette>> {
    data_.reset();
    return caors::unexpected{error};
  };
  auto& s = *data_;
  auto& p = *s.storage;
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
    for (auto& item : s.items) {
      gpu::binding entry{0, p.buffer.ref(), item.offset, item.pose->count * sizeof(columns)};
      item.group = d.request_bind_group(p.layout.ref(), {&entry, 1});
    }
  }
  while (s.current < s.items.size()) {
    auto& item = s.items[s.current];
    auto ready = item.group.try_take();
    if (!ready)
      return {};
    if (!*ready)
      return stop(ready->error().reason);
    item.pose->group = std::move(*ready).value();
    s.results[s.current++].data_ = item.pose;
  }
  if (!s.upload && s.commands.empty()) {
    auto encoder = d.create_command_encoder();
    if (!encoder)
      return stop(encoder.error());
    // 每个绑定只覆盖实际矩阵。对齐间隙既不上传，也不暴露给着色器。
    auto values = std::span(s.values);
    for (const auto& item : s.items) {
      auto size = item.pose->count;
      auto uploaded =
          encoder->upload_buffer(p.buffer.ref(), item.offset, std::as_bytes(values.first(size)));
      if (!uploaded)
        return stop(uploaded.error());
      values = values.subspan(size);
    }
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
  auto results = std::move(s.results);
  data_.reset();
  return results;
}

namespace {
std::optional<caors::result<joint_palette>>
single(std::optional<caors::result<caors::vector<joint_palette>>> result) {
  if (!result)
    return {};
  if (!*result)
    return caors::unexpected{result->error()};
  return std::move(result->value().front());
}
}
palette_request::palette_request(palette_request&&) noexcept = default;
palette_request& palette_request::operator=(palette_request&&) noexcept = default;
palette_request::~palette_request() = default;
caors::result<palette_request> palette_request::begin(const gpu::device& d,
                                                      palette_matrices matrices) {
  auto batch = palette_batch_request::begin(d, {&matrices, 1});
  if (!batch)
    return caors::unexpected{batch.error()};
  return palette_request(std::move(*batch));
}
std::optional<caors::result<joint_palette>> palette_request::advance_async() {
  return single(batch_.advance_async());
}
void palette_request::watch(gpu::detail::notification& node, bool attach) noexcept {
  batch_.watch(node, attach);
}
std::optional<caors::result<joint_palette>> palette_request::try_take(const gpu::device& d) {
  return single(batch_.try_take(d));
}
} // namespace granit::rendering
