// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include "../gpu/device_borrow.h"
#include <algorithm>
#include <cmath>
#include <granit/rendering/skin.h>

namespace granit::rendering {
namespace {
using columns = std::array<float, 12>;
static_assert(sizeof(columns) == 48);
constexpr gpu::binding_layout field{0, gpu::binding_kind::read_only_storage,
                                    gpu::shader_stage::vertex, sizeof(columns)};
struct palette_storage {
  std::size_t count{};
  gpu::buffer buffer;
  gpu::bind_group_layout layout;
  gpu::bind_group group;
};
auto invalid() { return caors::unexpected{caors::error{caors::errc::invalid_argument}}; }
}
struct palette_cache::data {
  struct slot {
    std::shared_ptr<palette_storage> page;
    std::optional<gpu::submission> pending;
  };
  std::array<slot, 3> pages;
  std::size_t next{};

  std::shared_ptr<palette_storage> take(const gpu::device& d, std::size_t count) {
    for (auto& [page, pending] : pages) {
      // 上传命令只持有缓冲，绑定组空闲不能证明上传已成功。
      if (pending) {
        auto done = pending->status();
        if (!done)
          continue;
        pending.reset();
        if (!*done)
          page.reset();
      }
      if (page && page->count == count && page.use_count() == 1 &&
          gpu::detail::device_borrow::group_idle(d, page->group.ref()))
        return std::move(page);
    }
    return {};
  }

  void put(slot entry) {
    for (auto& current : pages) {
      if (!current.page) {
        current = std::move(entry);
        return;
      }
    }
    pages[next] = std::move(entry);
    next = (next + 1) % pages.size();
  }
};
struct joint_palette::data {
  std::uint32_t first{}, count{};
  std::shared_ptr<const palette_storage> storage;
};
std::uint32_t joint_palette::size() const noexcept { return data_ ? data_->count : 0; }
std::uint32_t joint_palette::first_joint() const noexcept { return data_ ? data_->first : 0; }
std::uint32_t joint_palette::target_joint() const noexcept {
  return weight_ == 0 ? first_joint() : target_;
}
caors::result<joint_palette> joint_palette::interpolate(const joint_palette& target,
                                                        float weight) const noexcept {
  if (!data_ || !target.data_ || data_->storage != target.data_->storage ||
      size() != target.size() || weight_ != 0 || target.weight_ != 0 ||
      !(weight >= 0 && weight <= 1))
    return invalid();
  if (weight == 0 || *this == target)
    return *this;
  if (weight == 1)
    return target;
  // 批内所有矩阵由同一存储保活，目标只需保存偏移。
  auto sample = *this;
  sample.target_ = target.first_joint();
  sample.weight_ = weight;
  return sample;
}
gpu::bind_group_ref joint_palette::group() const noexcept {
  return data_ ? data_->storage->group.ref() : gpu::bind_group_ref{};
}
gpu::bind_group_layout_ref joint_palette::layout() const noexcept {
  return data_ ? data_->storage->layout.ref() : gpu::bind_group_layout_ref{};
}
struct palette_batch_request::state {
  gpu::bind_group_request group;
  gpu::queue queue;
  std::shared_ptr<palette_cache::data> cache;
  std::shared_ptr<palette_storage> storage;
  caors::vector<columns> values;
  caors::vector<joint_palette> results;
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
palette_batch_request::begin(const gpu::device& d, std::span<const palette_matrices> poses,
                             palette_cache* cache) {
  if (poses.empty())
    return invalid();
  try {
    auto s = std::make_unique<state>();
    s->queue = d.default_queue();
    if (s->queue.check(d, gpu::queue_operation::transfer).failed())
      return invalid();
    const auto caps = d.binding_limits();
    const auto limit = std::min(d.limits().max_buffer_size, caps.max_storage_binding_size);
    const auto capacity =
        std::min<std::uint64_t>({limit / sizeof(columns), SIZE_MAX / sizeof(columns), UINT32_MAX});
    std::size_t count = 0;
    for (auto matrices : poses) {
      if (matrices.empty() || matrices.size() > 256)
        return invalid();
      if (!caps.storage_offset_alignment || matrices.size() > capacity - count)
        return caors::unexpected{caors::error{caors::errc::unsupported}};
      count += matrices.size();
    }
    s->results.reserve(poses.size());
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
    if (cache) {
      if (!cache->data_)
        cache->data_ = std::make_shared<palette_cache::data>();
      s->cache = cache->data_;
      s->storage = s->cache->take(d, count);
    }
    if (!s->storage) {
      s->storage = std::make_shared<palette_storage>();
      s->storage->count = count;
      s->buffer = d.request_buffer(
          {count * sizeof(columns), gpu::buffer_usage::storage | gpu::buffer_usage::copy_dst});
      s->layout = d.request_bind_group_layout({&field, 1});
    }
    std::uint32_t first = 0;
    for (auto matrices : poses) {
      auto pose = std::make_shared<joint_palette::data>();
      pose->first = first;
      pose->count = static_cast<std::uint32_t>(matrices.size());
      first += pose->count;
      pose->storage = s->storage;
      s->results.emplace_back().data_ = std::move(pose);
    }
    return palette_batch_request(std::move(s));
  } catch (const std::bad_alloc&) {
    return caors::unexpected{caors::error{caors::errc::out_of_memory}};
  }
}
std::optional<caors::result<caors::vector<joint_palette>>> palette_batch_request::advance_async() {
  gpu::detail::device_borrow borrow(data_ ? data_->queue : gpu::queue{});
  return try_take(borrow.get());
}
std::optional<caors::result<gpu::queued<caors::vector<joint_palette>>>>
palette_batch_request::advance_queued_async() {
  gpu::detail::device_borrow borrow(data_ ? data_->queue : gpu::queue{});
  return try_take_queued(borrow.get());
}
void palette_batch_request::watch(gpu::detail::notification& node, bool attach) noexcept {
  auto& s = *data_;
  auto* waiter = attach ? &node : nullptr;
  using gpu::detail::async_access;
  if (s.storage->buffer.empty())
    async_access::attach(s.buffer, waiter);
  else if (s.storage->layout.empty())
    async_access::attach(s.layout, waiter);
  else if (s.storage->group.empty())
    async_access::attach(s.group, waiter);
  else
    async_access::watch_upload(s.queue, s.upload, node, attach);
}
std::optional<caors::result<caors::vector<joint_palette>>>
palette_batch_request::try_take(const gpu::device& d) {
  auto ready = advance(d, true);
  if (!ready)
    return {};
  if (!*ready)
    return caors::unexpected{ready->error()};
  return std::move(ready->value().value);
}
std::optional<caors::result<gpu::queued<caors::vector<joint_palette>>>>
palette_batch_request::try_take_queued(const gpu::device& d) {
  return advance(d, false);
}
std::optional<caors::result<gpu::queued<caors::vector<joint_palette>>>>
palette_batch_request::advance(const gpu::device& d, bool wait_for_upload) {
  if (!data_ || data_->queue.check(d, gpu::queue_operation::transfer).failed())
    return invalid();
  auto stop = [&](caors::error error) -> caors::result<gpu::queued<caors::vector<joint_palette>>> {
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
    gpu::binding entry{0, p.buffer.ref(), 0, s.values.size() * sizeof(columns)};
    s.group = d.request_bind_group(p.layout.ref(), {&entry, 1});
  }
  if (p.group.empty()) {
    auto ready = s.group.try_take();
    if (!ready)
      return {};
    if (!*ready)
      return stop(ready->error().reason);
    p.group = std::move(*ready).value();
  }
  if (!s.upload && s.commands.empty()) {
    auto encoder = d.create_command_encoder();
    if (!encoder)
      return stop(encoder.error());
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
  if (!done && wait_for_upload)
    return {};
  if (done && !*done)
    return stop(done->error());
  if (s.cache)
    s.cache->put({s.storage, done ? std::nullopt : s.upload});
  gpu::queued<caors::vector<joint_palette>> results{std::move(s.results), *s.upload};
  data_.reset();
  return results;
}

namespace {
std::optional<caors::result<gpu::queued<joint_palette>>>
single(std::optional<caors::result<gpu::queued<caors::vector<joint_palette>>>> result) {
  if (!result)
    return {};
  if (!*result)
    return caors::unexpected{result->error()};
  return gpu::queued<joint_palette>{std::move(result->value().value.front()),
                                    result->value().upload};
}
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
caors::result<palette_request>
palette_request::begin(const gpu::device& d, palette_matrices matrices, palette_cache* cache) {
  auto batch = palette_batch_request::begin(d, {&matrices, 1}, cache);
  if (!batch)
    return caors::unexpected{batch.error()};
  return palette_request(std::move(*batch));
}
std::optional<caors::result<joint_palette>> palette_request::advance_async() {
  return single(batch_.advance_async());
}
std::optional<caors::result<gpu::queued<joint_palette>>>
palette_request::try_take_queued(const gpu::device& d) {
  return single(batch_.try_take_queued(d));
}
std::optional<caors::result<gpu::queued<joint_palette>>> palette_request::advance_queued_async() {
  return single(batch_.advance_queued_async());
}
void palette_request::watch(gpu::detail::notification& node, bool attach) noexcept {
  batch_.watch(node, attach);
}
std::optional<caors::result<joint_palette>> palette_request::try_take(const gpu::device& d) {
  return single(batch_.try_take(d));
}
} // namespace granit::rendering
