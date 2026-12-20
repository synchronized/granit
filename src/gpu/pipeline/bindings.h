// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once
#include "backends/device_backend.h"
#include "core/resource_table.h"
#include <array>
#include <atomic>
#include <string>
#include <vector>

namespace granit::gpu::detail {
struct binding_limits {
  pipeline_limits pipeline{4, true, true, {65535, 65535, 65535}};
  std::uint32_t groups{4}, bindings{1000};
  std::uint64_t alignment[2]{256, 256};
  std::uint64_t range[2]{16384, 134217728};
  // 顺序为 uniform、storage、采样纹理、采样器。
  std::array<std::uint32_t, 4> stage{12, 8, 16, 16};
  std::array<std::uint32_t, 4> total{UINT32_MAX, UINT32_MAX, UINT32_MAX, UINT32_MAX};
  std::uint32_t dynamic[2]{8, 4};
  std::uint32_t stage_resources{UINT32_MAX};
};
struct resource_record;
using retained = std::shared_ptr<resource_record>;
struct dynamic_slot {
  std::size_t index;
  std::uint64_t alignment, maximum;
};
bool valid_module(shader_code) noexcept;
struct module_source {
  explicit module_source(shader_code);
  shader_code view() const noexcept {
    if (!words.empty())
      return shader_code::validated_spirv(words);
    auto bytes = text.view();
    return shader_code::wgsl({reinterpret_cast<const char*>(bytes.data()), bytes.size()});
  }
  std::vector<std::uint32_t> words;
  caors::shared_byte_buffer text;
  std::size_t hash{};
  bool operator==(const module_source&) const noexcept;
};
struct pipeline_state {
  std::string entry, fragment;
  std::array<std::vector<pipeline_constant>, 2> constants;
  std::uint32_t samples{};
  depth_state depth{};
  blend_mode blend{};
  std::vector<vertex_stream_layout> streams;
  std::vector<vertex_attribute> attributes;
  std::array<std::uint32_t, 8> ends{};
  bool operator==(const pipeline_state&) const = default;
};
struct binding_data {
  std::unique_ptr<pipeline_state> pipeline;
  std::vector<dynamic_slot> dynamic;
  std::vector<binding_layout> fields;
  std::vector<binding> entries;
  std::vector<retained> dependencies;
};
struct initialized_range {
  std::uint64_t begin, end;
};
struct resource_record : publication_count {
  // 仅宿主线程查询时分配诊断号。多个公开身份可共享这一条记录。
  std::uint64_t diagnostic_id{};
  std::unique_ptr<std::array<char, 256>> debug_name;
  bool name_assigned{};
  // 取得视图持有期间，所属代不会退休。录制线程只读资格，完成点由宿主串行设置。
  native_chain* chain{};
  std::atomic<bool> expired{}, mapping{};
  std::optional<completion_point> rendered;
  // 只在宿主提交时访问。缓冲区用字节，纹理用展平后的层和 mip 编号。
  std::vector<initialized_range> scheduled;
  request_stage kind{};
  buffer_desc desc{};
  texture_desc image{};
  texture_view_desc view{};
  sampler_desc sampling{};
  // 逆序析构，先释放原生视图，再撤销父纹理保活。
  std::shared_ptr<resource_record> parent;
  std::unique_ptr<binding_data> bindings;
  // 代码必须比后端反射对象活得更久。
  std::unique_ptr<module_source> source;
  std::unique_ptr<native_resource> native;
};
using resources = resource_table<resource_record>;

inline bool valid_sample(const resource_record& obj, request_stage kind) noexcept {
  if (obj.kind != kind || obj.chain)
    return false;
  if (kind == request_stage::sampler)
    return obj.sampling.compare == compare_mode::disabled;
  return kind == request_stage::texture_view && obj.view.layer_count == 1 &&
         (obj.image.usage | texture_usage::sampled) == obj.image.usage;
}

class pipeline_cache;
retained retain_group(resources&, bind_group_ref) noexcept;
binding_limits query_binding_limits(native_task&) noexcept;
caors::errc check_shader_bindings(const binding_limits&, std::span<const reflected_entry>) noexcept;
bool compatible(const binding_data&, const shader_binding&);
native_resource* create_pipeline(native_task&, const resource_record&, const resource_params&);
native_resource* create_bindings(native_task&, const resource_record&);
caors::errc prepare_bindings(native_task&, resources&, std::unique_ptr<pipeline_cache>&,
                             const resource_params&, retained&);
} // namespace granit::gpu::detail
