// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once
#include "../../shared/resource_shape.h"
#include "command/profiling.h"
#include "command/timeline.h"
#include "memory/staging.h"
#include "pipeline/bindings.h"
#include <atomic>
#include <caors/containers/vector.h>
#include <cstring>

namespace granit::gpu::detail {
enum class access_kind {
  upload,
  upload_texture,
  read_buffer,
  read_texture,
  transfer,
  clear_attachment,
  load_attachment,
  draw,
  dispatch
};
enum class pass_kind { outside, render, compute, failed };
struct draw_range {
  retained buffer;
  std::uint64_t offset{}, begin{}, size{};
};
struct command_use {
  // 单组沿用 source，只有多组通道分配数组。
  caors::vector<retained> groups;
  std::span<const retained> inputs() const noexcept {
    if (source)
      return {&source, 1};
    return groups;
  }
  caors::vector<draw_range> streams;
  draw_range indices;
  index_format index_type{};
  scissor_rect clip{};
  caors::vector<std::uint32_t> offsets;
  std::unique_ptr<upload_slice> slice;
  bool in_flight{};
  command_use() = default;
  command_use(command_use&&) noexcept = default;
  static void track(const retained& object, bool entering) noexcept {
    if (!object)
      return;
    if (object->native)
      object->native->charge.flight(entering);
    track(object->parent, entering);
    if (object->bindings)
      for (const auto& dep : object->bindings->dependencies)
        track(dep, entering);
  }
  template <class F> bool visit_resources(F visit) const noexcept {
    if (!visit(source) || !visit(target) || !visit(depth))
      return false;
    for (const auto& group : groups)
      if (!visit(group))
        return false;
    for (const auto& s : streams)
      if (!visit(s.buffer))
        return false;
    return visit(indices.buffer);
  }
  void flight(bool entering) noexcept {
    visit_resources([&](const retained& r) {
      track(r, entering);
      return true;
    });
    if (staging)
      staging->charge.flight(entering);
    if (slice)
      slice->page->buffer->charge.flight(entering);
    in_flight = entering;
  }
  ~command_use() {
    if (in_flight)
      flight(false);
  }
  access_kind kind{access_kind::transfer};
  retained source, target, depth;
  attachment_load depth_load{};
  float depth_clear{};
  std::unique_ptr<native_resource> staging;
  texture_region region{};
  std::size_t stride{}, pitch{};
  bool complete{};
  // 仅独占新纹理的请求可按连续满宽条带初始化，外部批次仍须整级首写。
  bool initializing{};
  // 源末行可以没有尾部填充。Web 复制时同时清零暂存行尾。
  void copy_input(std::byte* dst, const std::byte* input) const noexcept {
    if (kind != access_kind::upload_texture) {
      std::memcpy(dst, input, static_cast<std::size_t>(size));
      return;
    }
    auto info = format_info(target->image.format);
    auto row = std::size_t(1 + (region.width - 1) / info.block_width) * info.bytes_per_block;
    for (std::size_t y = 0; y < size / pitch; ++y) {
      std::memcpy(dst + y * pitch, input + y * stride, row);
      if (pitch > row)
        std::memset(dst + y * pitch + row, 0, pitch - row);
    }
  }
  std::uint64_t start{};
  std::uint64_t offset{}, size{};
};
struct recorded_work : execution {
  const recorded_work* recorded() const noexcept override { return this; }
  memory_pool* memory{};
  caors::errc stage_error{};
  transfer_issue rejection{transfer_issue::failed};
  caors::vector<command_use> uses;
  void admitted() noexcept override {
    for (auto& use : uses)
      use.flight(true);
  }
  measurements samples;
  void settle(std::optional<completion_point> point) noexcept override { samples.publish(point); }
  virtual void name(std::string_view, bool) noexcept {}
  virtual void group(std::string_view, bool) noexcept {}
  virtual bool timestamps(profile_kind) noexcept { return false; }
  virtual void prepare_custom() noexcept {}
  virtual void stamp(unsigned, bool) noexcept {}
  unsigned start_sample(profile_kind kind, std::string_view label) noexcept {
    if (!samples.owner || !samples.owner->enabled.load())
      return 0;
    auto id = samples.reserve(kind, label, timestamps(kind));
    if (id)
      stamp(id, true);
    return id;
  }
  pass_kind active{};
  // 由开始通道时的访问记录保活，后续绘制不得重新从公开身份查找。
  std::size_t render_start{};
  std::span<const retained> render_inputs() const noexcept { return uses[render_start].inputs(); }
  resource_record* acquired{};
  texture_format attachment_format{};
  scissor_rect bounds{};
  bool has_depth{};
  std::uint32_t max_bind_groups{};
  std::uint32_t max_groups[3]{};
  bool rendering{};
  virtual bool stage(command_use&, const std::byte*) noexcept = 0;
  virtual bool pass(pass_action, const command_use*, std::uint32_t, std::uint32_t,
                    std::uint32_t) noexcept = 0;
  virtual void encode(const command_use&, std::uint64_t) noexcept = 0;
  virtual void marker(std::string_view label) noexcept = 0;
  virtual bool finish() noexcept = 0;
  virtual bool quiet() const noexcept { return true; }
};
std::unique_ptr<recorded_work> begin_commands(native_task&) noexcept;

// 宿主持有节点，工作线程只发布归还信号，避免在工作线程释放原生依赖。
bool valid_label(std::string_view) noexcept;
struct recording {
  bool initializing_texture{};
  debug_region* top{};
  bool inside_scope() const noexcept { return top && top->inside_; }
  unsigned outer_sample() noexcept {
    auto* scope = top;
    while (scope && !scope->sample_)
      scope = scope->previous_;
    if (commands().samples.pass && (!scope || !scope->inside_))
      return commands().samples.pass;
    return scope ? scope->sample_ : 0;
  }
  void detach() noexcept {
    while (top) {
      top->owner_ = nullptr;
      top = top->previous_;
    }
  }
  resources* table{};
  std::atomic<bool> stopped{}, returned{};
  batch work;
  recorded_work& commands() noexcept { return static_cast<recorded_work&>(**work); }
};
}
