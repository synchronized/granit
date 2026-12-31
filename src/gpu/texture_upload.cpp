// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include "command/recording.h"
#include "device_borrow.h"
#include <algorithm>
#include <caors/containers/vector.h>
#include <granit/gpu/texture_upload.h>

namespace granit::gpu {
namespace {
auto fail(caors::errc code = caors::errc::invalid_argument) {
  return caors::unexpected{caors::error{code}};
}
struct level {
  texture_region region;
  texture_copy_layout layout;
  caors::shared_byte_buffer owner;
  std::span<const std::byte> bytes;
};
struct cursor {
  std::size_t index{};
  std::uint64_t row{};
};
} // namespace

struct texture_upload_request::state {
  gpu::queue queue;
  caors::vector<level> levels;
  std::uint32_t block_height{};
  cursor accepted, recorded;
  std::optional<texture_request> opening;
  texture candidate;
  command_buffer commands;
  std::optional<submission> observer;

  template <class Source>
  static caors::result<texture_upload_request> start(const device& d, texture_desc desc,
                                                     std::span<const Source> sources) {
    if ((desc.usage | texture_usage::copy_dst) != desc.usage || sources.empty() ||
        sources.size() != std::uint64_t(desc.layers) * desc.mip_levels)
      return fail();
    auto checked = d.check_texture(desc);
    if (!checked)
      return caors::unexpected{checked.error()};
#if defined(__cpp_exceptions)
    try {
#endif
      auto s = std::make_unique<state>();
      s->queue = d.default_queue();
      s->block_height = detail::format_info(desc.format).block_height;
      if (sources.size() > s->levels.max_size())
        return fail();
      s->levels.resize(sources.size());
      for (const auto& src : sources) {
        if (src.layer >= desc.layers || src.mip >= desc.mip_levels || src.mip >= 32)
          return fail();
        auto& dst = s->levels[std::size_t(src.layer) * desc.mip_levels + src.mip];
        if (!dst.bytes.empty())
          return fail();
        dst.region = {src.mip,
                      src.layer,
                      0,
                      0,
                      std::max(1u, desc.width >> src.mip),
                      std::max(1u, desc.height >> src.mip)};
        auto layout = compute_texture_layout(desc, dst.region, src.layout);
        if constexpr (std::is_same_v<Source, texture_upload_source>) {
          dst.owner = src.bytes;
          dst.bytes = dst.owner.view();
        } else {
          dst.bytes = src.bytes;
        }
        if (!layout || layout->required_bytes > dst.bytes.size() || layout->row_pitch > SIZE_MAX)
          return fail();
        dst.layout = *layout;
        dst.bytes = dst.bytes.subspan(static_cast<std::size_t>(src.layout.offset));
      }
      s->opening.emplace(d.request_texture(desc));
      return texture_upload_request(std::move(s));
#if defined(__cpp_exceptions)
    } catch (const std::bad_alloc&) {
      return fail(caors::errc::out_of_memory);
    }
#endif
  }
};

texture_upload_request::texture_upload_request(std::unique_ptr<state> s) noexcept
    : data_(std::move(s)) {}
texture_upload_request::texture_upload_request(texture_upload_request&&) noexcept = default;
texture_upload_request&
texture_upload_request::operator=(texture_upload_request&&) noexcept = default;
texture_upload_request::~texture_upload_request() = default;
void texture_upload_request::cancel() noexcept { data_.reset(); }

caors::result<texture_upload_request>
texture_upload_request::begin(const device& d, texture_desc desc,
                              std::span<const texture_upload_source> sources) {
  return state::start(d, desc, sources);
}
caors::result<texture_upload_request>
texture_upload_request::begin_borrowed(const device& d, texture_desc desc,
                                       std::span<const borrowed_texture_upload_source> sources) {
  return state::start(d, desc, sources);
}

std::optional<caors::result<queued<texture>>> texture_upload_request::advance_queued_async() {
  detail::device_borrow borrow(data_ ? data_->queue : queue{});
  return try_take_queued(borrow.get());
}
void texture_upload_request::watch(detail::notification& node, bool attach) noexcept {
  if (data_->opening)
    detail::async_access::attach(*data_->opening, attach ? &node : nullptr);
  else
    detail::async_access::watch_upload(data_->queue, data_->observer, node, attach);
}
std::optional<caors::result<texture>> texture_upload_request::advance_async() {
  detail::device_borrow borrow(data_ ? data_->queue : queue{});
  return try_take(borrow.get());
}

caors::result<bool> texture_upload_request::record(const device& d) {
  auto& s = *data_;
  auto batch = d.create_upload_batch();
  if (!batch)
    return caors::unexpected{batch.error().reason};
  // 后端在追加时立即记录布局转换，首条带的丢弃语义必须在录制前可见。
  // 整批只写本请求独占的候选，外部不能向其追加其他操作。
  batch->work_.ptr_->initializing_texture = true;
  auto next = s.accepted;
  auto space = batch->remaining().bytes;
  bool any = false;
  while (next.index < s.levels.size() && batch->remaining().operations) {
    const auto& src = s.levels[next.index];
    const auto pitch = (src.layout.row_bytes + 255) & ~std::uint64_t{255};
    auto rows = std::min(space / pitch, src.layout.rows - next.row);
    if (!rows)
      break;
    auto region = src.region;
    region.y = static_cast<std::uint32_t>(next.row * s.block_height);
    // 后端暂存计费可能包含多份副本。先交付已有工作，空批才缩小条带。
    while (true) {
      region.height = static_cast<std::uint32_t>(
          std::min<std::uint64_t>(rows * s.block_height, src.region.height - region.y));
      auto result =
          batch->upload_texture(s.candidate.ref(), region,
                                {next.row * src.layout.row_pitch, src.layout.row_pitch}, src.bytes);
      if (result)
        break;
      auto issue = result.error().issue;
      if (issue != transfer_issue::budget_limit && issue != transfer_issue::busy)
        return caors::unexpected{result.error().reason};
      if (any) {
        rows = 0;
        break;
      }
      if (issue == transfer_issue::busy)
        return false;
      if (rows == 1)
        return caors::unexpected{result.error().reason};
      rows /= 2;
    }
    if (!rows)
      break;
    any = true;
    space -= rows * pitch;
    next.row += rows;
    if (next.row != src.layout.rows)
      break;
    next = {next.index + 1, 0};
  }
  if (!any)
    return fail(caors::errc::out_of_memory);
  auto cmd = std::move(*batch).finish();
  if (!cmd)
    return caors::unexpected{cmd.error().reason};
  s.commands = std::move(*cmd);
  s.recorded = next;
  return true;
}

std::optional<caors::result<texture>> texture_upload_request::try_take(const device& d) {
  auto ready = advance(d, true);
  if (!ready)
    return {};
  if (!*ready)
    return caors::unexpected{ready->error()};
  return std::move(ready->value().value);
}
std::optional<caors::result<queued<texture>>>
texture_upload_request::try_take_queued(const device& d) {
  return advance(d, false);
}
std::optional<caors::result<queued<texture>>>
texture_upload_request::advance(const device& d, bool wait_for_upload) {
  if (!data_)
    return fail();
  auto& s = *data_;
  auto stop = [&](caors::error e) -> caors::result<queued<texture>> {
    cancel();
    return caors::unexpected{e};
  };
  if (auto error = s.queue.check(d, queue_operation::transfer); error.failed()) {
    detail::device_borrow original(s.queue);
    if (s.queue.check(original.get(), queue_operation::transfer).failed())
      return stop(caors::errc::cancelled);
    return fail();
  }
  if (s.opening) {
    auto ready = s.opening->try_take();
    if (!ready)
      return {};
    if (!*ready)
      return stop(ready->error().reason);
    s.candidate = std::move(*ready).value();
    s.opening.reset();
  }
  auto deliver = [&]() -> caors::result<queued<texture>> {
    auto finished = std::move(data_);
    return queued<texture>{std::move(finished->candidate), *finished->observer};
  };
  if (s.observer) {
    auto done = s.observer->status();
    if (done && !*done)
      return stop(done->error());
    if ((done || !wait_for_upload) && s.accepted.index == s.levels.size())
      return deliver();
    if (!done)
      return {};
    s.observer.reset();
  }
  if (s.commands.empty()) {
    auto ready = record(d);
    if (!ready)
      return stop(ready.error());
    if (!*ready)
      return {};
  }
  auto receipt = s.queue.submit(s.commands);
  if (receipt.retry_after_poll())
    return {};
  if (!receipt.accepted() || !receipt.observer)
    return stop(receipt.reason.failed() ? receipt.reason
                                        : caors::error{caors::errc::backend_failure});
  s.accepted = s.recorded;
  s.observer = std::move(receipt.observer);
  // 前序条带已逐批确认成功，最后一批的观察者覆盖剩余工作。
  if (!wait_for_upload && s.accepted.index == s.levels.size()) {
    auto done = s.observer->status();
    if (done && !*done)
      return stop(done->error());
    return deliver();
  }
  return {};
}
} // namespace granit::gpu
