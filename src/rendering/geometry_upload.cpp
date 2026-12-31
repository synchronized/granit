// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include "../gpu/device_borrow.h"
#include <caors/containers/vector.h>
#include <caors/core/byte_buffer.h>
#include <cmath>
#include <cstring>
#include <granit/rendering/geometry_upload.h>

namespace granit::rendering {
namespace {
auto fail(caors::errc code = caors::errc::invalid_argument) {
  return caors::unexpected{caors::error{code}};
}
bool valid_indices(index_data input, std::uint32_t vertices) {
  auto width = gpu::index_format_size(input.format);
  if (!width || input.bytes.empty() || input.bytes.size() % width ||
      input.bytes.size() / width > UINT32_MAX)
    return false;
  // 原始字节可来自未对齐的文件切片。
  for (std::size_t i = 0; i < input.bytes.size(); i += width) {
    if (width == 2) {
      std::uint16_t value;
      std::memcpy(&value, input.bytes.data() + i, sizeof(value));
      if (value >= vertices)
        return false;
    } else {
      std::uint32_t value;
      std::memcpy(&value, input.bytes.data() + i, sizeof(value));
      if (value >= vertices)
        return false;
    }
  }
  return true;
}
}

struct geometry_upload_request::state {
  gpu::queue queue;
  std::optional<gpu::buffer_request> opening;
  caors::byte_buffer bytes;
  std::uint32_t vertices{};
  caors::vector<vertex_stream> streams;
  caors::vector<vertex_attribute> fields;
  std::optional<index_stream> indices;
  geometry candidate;
  std::uint32_t joints{};
  gpu::command_buffer commands;
  std::optional<gpu::submission> observer;
};
geometry_upload_request::geometry_upload_request(std::unique_ptr<state> data)
    : data_(std::move(data)) {}
geometry_upload_request::geometry_upload_request(geometry_upload_request&&) noexcept = default;
geometry_upload_request&
geometry_upload_request::operator=(geometry_upload_request&&) noexcept = default;
geometry_upload_request::~geometry_upload_request() = default;
std::optional<caors::result<geometry, caors::error>> geometry_upload_request::advance_async() {
  gpu::detail::device_borrow borrow(data_ ? data_->queue : gpu::queue{});
  return try_take(borrow.get());
}
std::optional<caors::result<gpu::queued<geometry>>>
geometry_upload_request::advance_queued_async() {
  gpu::detail::device_borrow borrow(data_ ? data_->queue : gpu::queue{});
  return try_take_queued(borrow.get());
}
void geometry_upload_request::watch(gpu::detail::notification& node, bool attach) noexcept {
  if (auto* op = pending())
    gpu::detail::async_access::attach(*op, attach ? &node : nullptr);
  else
    gpu::detail::async_access::watch_upload(data_->queue, data_->observer, node, attach);
}

void geometry_upload_request::cancel() noexcept { data_.reset(); }

caors::result<geometry_upload_request> geometry_upload_request::begin(const gpu::device& device,
                                                                      geometry_upload_desc desc) {
  gpu::detail::vertex_ends ends{};
  if (!desc.vertex_count || desc.streams.empty() || desc.streams.size() > ends.size())
    return fail();
  std::array<gpu::vertex_stream_layout, std::tuple_size_v<gpu::detail::vertex_ends>> layout{};
  for (std::size_t i = 0; i < desc.streams.size(); ++i)
    layout[i].stride = desc.streams[i].stride;
  if (!gpu::detail::valid_vertex_layout(
          {std::span(layout).first(desc.streams.size()), desc.attributes}, ends))
    return fail();
  std::size_t size = 0;
  for (std::size_t i = 0; i < desc.streams.size(); ++i) {
    auto& stream = desc.streams[i];
    auto required = std::uint64_t(desc.vertex_count - 1) * stream.stride + ends[i];
    if (required > stream.bytes.size() || required > SIZE_MAX - size)
      return fail();
    size += static_cast<std::size_t>(required);
  }
  constexpr std::uint32_t stride = 8 * sizeof(float);
  if (!desc.skin.empty()) {
    if (desc.skin.size() != desc.vertex_count || desc.skin.size() > (SIZE_MAX - size) / stride ||
        desc.streams.size() == ends.size() || desc.attributes.size() > 14)
      return fail();
    for (auto a : desc.attributes)
      if (a.location == 5 || a.location == 6)
        return fail();
    size += desc.skin.size() * stride;
  }
  auto usage = gpu::buffer_usage::vertex | gpu::buffer_usage::copy_dst;
  if (desc.indices) {
    auto length = desc.indices->bytes.size();
    if (length > SIZE_MAX - size || size + length > SIZE_MAX - 3 ||
        !valid_indices(*desc.indices, desc.vertex_count))
      return fail();
    size = (size + length + 3) & ~std::size_t{3};
    usage = usage | gpu::buffer_usage::index;
  }
  auto queue = device.default_queue();
  if (queue.check(device, gpu::queue_operation::transfer).failed())
    return fail(caors::errc::cancelled);
  try {
    auto s = std::make_unique<state>();
    s->queue = std::move(queue);
    s->vertices = desc.vertex_count;
    if (size > PTRDIFF_MAX)
      return fail();
    if (!s->bytes.try_reserve(size))
      return fail(caors::errc::out_of_memory);
    s->fields.assign(desc.attributes.begin(), desc.attributes.end());
    for (std::size_t i = 0; i < desc.streams.size(); ++i) {
      auto& stream = desc.streams[i];
      auto length = std::size_t(desc.vertex_count - 1) * stream.stride + ends[i];
      s->streams.push_back({{}, s->bytes.size(), stream.stride});
      s->bytes.append(stream.bytes.first(length));
    }
    if (!desc.skin.empty()) {
      auto slot = static_cast<std::uint32_t>(s->streams.size());
      s->streams.push_back({{}, s->bytes.size(), stride});
      s->fields.push_back({5, slot, 0, vertex_format::float4});
      s->fields.push_back({6, slot, 16, vertex_format::float4});
      for (auto& v : desc.skin) {
        float sum = 0;
        float values[8]{};
        for (unsigned i = 0; i < 4; ++i) {
          if (v.joints[i] >= 256 || !std::isfinite(v.weights[i]) || v.weights[i] < 0)
            return fail();
          s->joints = std::max(s->joints, v.joints[i] + 1);
          values[i] = static_cast<float>(v.joints[i]);
          sum += values[i + 4] = v.weights[i];
        }
        if (std::abs(sum - 1.f) > 1e-4f)
          return fail();
        s->bytes.append(std::as_bytes(std::span(values)));
      }
    }
    if (desc.indices) {
      auto [bytes, format] = *desc.indices;
      const auto offset = s->bytes.size();
      s->bytes.append(bytes);
      // 只清零四字节对齐所需的尾部，不逐字节构造和销毁整份几何快照。
      s->bytes.resize(size);
      s->indices =
          index_stream{{},
                       offset,
                       static_cast<std::uint32_t>(bytes.size() / gpu::index_format_size(format)),
                       format};
    }
    s->opening.emplace(device.request_buffer({size, usage}));
    return geometry_upload_request(std::move(s));
  } catch (const std::bad_alloc&) {
    return fail(caors::errc::out_of_memory);
  }
}

gpu::buffer_request* geometry_upload_request::pending() noexcept {
  return data_ && data_->opening ? &*data_->opening : nullptr;
}
const gpu::submission* geometry_upload_request::submitted() const noexcept {
  return data_ && data_->observer ? &*data_->observer : nullptr;
}
caors::result<void> geometry_upload_request::record(const gpu::device& d, gpu::buffer buffer) {
  auto& s = *data_;
  s.opening.reset();
  try {
    auto owner = geometry_buffer::adopt(d, std::move(buffer));
    if (!owner)
      return caors::unexpected{owner.error()};
    for (auto& stream : s.streams)
      stream.buffer = *owner;
    if (s.indices)
      s.indices->buffer = *owner;
    auto geo = geometry::create(d, s.vertices, s.streams, s.fields, s.indices);
    if (!geo)
      return caors::unexpected{geo.error()};
    auto encoder = d.create_command_encoder();
    if (!encoder)
      return caors::unexpected{encoder.error()};
    auto bytes = std::move(s.bytes);
    auto uploaded = encoder->upload_buffer(owner->ref(), 0, bytes.view());
    if (!uploaded)
      return uploaded;
    auto cmd = std::move(*encoder).finish();
    if (!cmd)
      return caors::unexpected{cmd.error()};
    s.commands = std::move(*cmd);
    geo->joints_ = s.joints;
    s.candidate = std::move(*geo);
    return {};
  } catch (const std::bad_alloc&) {
    return fail(caors::errc::out_of_memory);
  }
}
std::optional<caors::result<geometry>> geometry_upload_request::try_take(const gpu::device& d) {
  auto ready = advance(d, true);
  if (!ready)
    return {};
  if (!*ready)
    return caors::unexpected{ready->error()};
  return std::move(ready->value().value);
}
std::optional<caors::result<gpu::queued<geometry>>>
geometry_upload_request::try_take_queued(const gpu::device& d) {
  return advance(d, false);
}
std::optional<caors::result<gpu::queued<geometry>>>
geometry_upload_request::advance(const gpu::device& d, bool wait_for_upload) {
  if (!data_ || data_->queue.check(d, gpu::queue_operation::transfer).failed())
    return fail();
  auto stop = [&](caors::error reason) -> caors::result<gpu::queued<geometry>> {
    cancel();
    return caors::unexpected{reason};
  };
  if (auto* opening = pending()) {
    auto ready = opening->try_take();
    if (!ready)
      return {};
    if (!*ready)
      return stop(ready->error().reason);
    auto recorded = record(d, std::move(*ready).value());
    if (!recorded)
      return stop(recorded.error());
  }
  if (!submitted()) {
    auto receipt = data_->queue.submit(data_->commands);
    if (receipt.retry_after_poll())
      return {};
    if (!receipt.accepted() || !receipt.observer)
      return stop(receipt.reason.failed() ? receipt.reason
                                          : caors::error{caors::errc::backend_failure});
    data_->observer = receipt.observer;
  }
  auto done = submitted()->status();
  if (!done && wait_for_upload)
    return {};
  if (done && !*done)
    return stop(done->error());
  auto completed = std::move(data_);
  return gpu::queued<geometry>{std::move(completed->candidate), *completed->observer};
}
} // namespace granit::rendering
