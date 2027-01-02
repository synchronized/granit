// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include "../../gpu/device_borrow.h"
#include "../../rendering/draw_access.h"
#include "../../rendering/draw_list_access.h"
#include "../../shared/cpu_profile.h"
#include "../mask.h"
#include "../skin_instance.h"
#include "storage.h"
#include <algorithm>
#include <bit>
#include <caors/containers/string.h>
#include <caors/containers/vector.h>
#include <cmath>
#include <granit/standard/forward/forward.h>
#include <granit/standard/material/surface.h>
#include <string>
namespace granit::rendering {
namespace rg = render_graph;
forward_layout_issue check_forward_layout(const geometry& source, forward_inputs inputs) noexcept {
  std::array<gpu::vertex_stream_layout, 7> streams{};
  if (source.streams().size() > streams.size())
    return forward_layout_issue::too_many_streams;
  std::size_t count = 0;
  for (auto& stream : source.streams())
    streams[count++].stride = stream.stride;
  return check_forward_layout(
      gpu::vertex_layout{std::span(streams).first(count), source.attributes()}, inputs);
}
struct forward_opaque::data {
  gpu::queue queue;
  gpu::texture_format format{};
  key<rg::version> color, depth;
  std::optional<shadow_maps> shadows;
  std::optional<environment_light> environment;
  bool sky{};
  bool far_sky{};
  std::shared_ptr<const data> foreground, background;
  caors::vector<material> materials;
  caors::vector<geometry> meshes;
  caors::vector<joint_palette> poses;
  std::shared_ptr<detail::forward_storage> storage;
  gpu::buffer instances;
  gpu::bind_group view_group;
  caors::vector<gpu::graphics_pipeline> pipelines;
  caors::vector<std::size_t> pipeline_indices;
  caors::vector<rg::opaque_draw> draws, early;
  bool prepass{}, direct{};
  forward_paths paths{};
};
namespace {
constexpr std::size_t light_bytes = forward_lighting::rows * sizeof(caors::vec4);
static_assert(light_bytes == 1040);
constexpr auto fragment_stage = gpu::shader_stage::fragment;
constexpr gpu::binding_layout lit_layout[] = {
    {1, gpu::binding_kind::uniform_buffer, fragment_stage, light_bytes}};
constexpr gpu::binding_layout shadow_layout[] = {
    lit_layout[0],
    {2, gpu::binding_kind::uniform_buffer, fragment_stage, 320},
    {3, gpu::binding_kind::texture, fragment_stage},
    {4, gpu::binding_kind::texture, fragment_stage},
    {5, gpu::binding_kind::texture, fragment_stage},
    {6, gpu::binding_kind::texture, fragment_stage}};
constexpr gpu::binding_layout env_layout[] = {
    {7, gpu::binding_kind::uniform_buffer, fragment_stage, 96},
    {8, gpu::binding_kind::texture, fragment_stage},
    {9, gpu::binding_kind::sampler, fragment_stage}};
forward_inputs required_inputs(const material_template& surface) {
  if (surface.group_index() != 1)
    return forward_inputs::basic;
  return surface.resource_parameters().size() ==
                 standard_surface_layout::textured_description().resources.size()
             ? forward_inputs::textured
         : surface.layout().resource(standard_surface_layout::normal_map)
             ? forward_inputs::mapped
             : forward_inputs::mapped_no_normal;
}

bool compatible(const gpu::reflected_entry& entry, std::span<const gpu::binding_layout> layout,
                std::span<const resource_parameter_desc> resources = {}) {
  if (!standard_surface_layout::matches_block(entry, 1, !resources.empty()) ||
      entry.bindings.size() != layout.size() + 1 + resources.size())
    return false;
  for (const auto& resource : resources) {
    auto field = std::ranges::find_if(entry.bindings, [&](const auto& b) {
      return b.group == 1 && b.binding == resource.bindings.front();
    });
    if (field == entry.bindings.end() || field->kind != resource.kind ||
        field->sampling != resource.sampling || field->visibility != fragment_stage)
      return false;
  }
  std::size_t members = resources.empty() ? 3 : standard_surface_layout::mapped_byte_size / 16;
  for (auto& expected : layout) {
    auto in_view = [&](const auto& field) {
      return field.group == 0 && field.binding == expected.binding;
    };
    auto b = std::ranges::find_if(entry.bindings, in_view);
    if (b == entry.bindings.end() || b->kind != expected.kind || b->visibility != fragment_stage ||
        b->min_size != expected.min_size || b->sampling != expected.sampling)
      return false;
    if (expected.kind != gpu::binding_kind::uniform_buffer)
      continue;
    // 每个视图常量块都恰好是一列 float4 数组，长度由绑定布局决定。
    auto m = std::ranges::find_if(entry.members, in_view);
    if (m == entry.members.end() || m->offset || m->size != 16 || m->alignment != 16 ||
        m->stride != 16 || m->count != expected.min_size / 16)
      return false;
    ++members;
  }
  return entry.members.size() == members;
}
}
struct opaque_request::lighting_job {
  struct vertex_source {
    gpu::shader_library library;
    caors::string vertex, entry;
    caors::vector<gpu::vertex_stream_layout> streams{};
    caors::vector<gpu::vertex_attribute> fields{};
    gpu::raster_state raster{};
  };
  caors::vector<vertex_source> vertices;
  caors::vector<caors::vec4> transforms;
  std::shared_ptr<detail::forward_storage> storage;
  std::optional<gpu::buffer_request> instance_request;
  std::optional<forward_lighting> lights;
  std::optional<shadow_maps> maps;
  std::array<caors::vec4, 20> constants{};
  std::uint64_t shadow_offset{}, env_offset{}, uniform_bytes{}, instance_offset{};
  std::array<caors::vec4, 6> environment_rows{};
  gpu::shader_library library;
  const gpu::shader_artifact* shader;
  const gpu::reflected_entry* entry;
  struct mapped_program {
    gpu::shader_program::stages stages{};
    const gpu::reflected_entry* entry{};
  };
  caors::string fragment_name;
  mapped_program masked_cast{};
  mapped_program mapped[2]{}, textured[2]{}, uv[2]{};
  mapped_program& select(forward_inputs inputs, bool blend) {
    if (inputs == forward_inputs::mapped_no_normal)
      return uv[blend];
    return inputs == forward_inputs::textured ? textured[blend] : mapped[blend];
  }
  const gpu::shader_artifact* paired_vertex{};
  const gpu::shader_artifact* blend_vertex{};
  const gpu::shader_artifact* blended{};
  const gpu::reflected_entry* blend_entry{};
  gpu::bind_group_layout_request layout_request;
  gpu::buffer_request buffer_request;
  gpu::bind_group_layout layout;
  gpu::buffer buffer;
  std::optional<gpu::submission> upload;
  bool bindings_started{};
  bool uploaded{};
  gpu::bind_group_request view_group;
  gpu::bind_group cached_sky;
  lighting_job(const gpu::device& d, const forward_lighting* l, gpu::shader_library lib,
               const gpu::shader_artifact* fs, const gpu::reflected_entry* info,
               std::span<const gpu::binding_layout> bindings, const shadow_maps* images,
               std::uint32_t index, bool environment, detail::forward_pool* pool,
               gpu::upload_policy uploads)
      : storage(pool ? pool->take(d, uploads) : nullptr), library(std::move(lib)), shader(fs),
        entry(info) {
    if (storage) {
      // 同一场景池的 Cube 与图集路径相差两个绑定，混合物体出现时切回图集。
      if (storage->binding_count == bindings.size())
        layout = std::move(storage->layout);
      else
        storage->layout = {};
      storage->binding_count = bindings.size();
    }
    if (!bindings.empty() && layout.empty())
      layout_request = d.request_bind_group_layout(bindings);
    if (bindings.empty())
      return;
    // 同一次上传的只读常量共用一个缓冲。保持反射大小不变，仅对齐绑定起点。
    const auto alignment = std::max<std::uint64_t>(4, d.binding_limits().uniform_offset_alignment);
    auto append = [&](std::uint64_t bytes) {
      auto offset = (uniform_bytes + alignment - 1) / alignment * alignment;
      uniform_bytes = offset + bytes;
      return offset;
    };
    if (l) {
      lights = *l;
      uniform_bytes = light_bytes;
    }
    if (images) {
      maps = *images;
      constants = images->data_->rows;
      constants[19][0] = float(index);
      shadow_offset = append(sizeof(constants));
    }
    if (environment)
      env_offset = append(sizeof(environment_rows));
  }
  void request_buffers(const gpu::device& d, std::uint64_t instances = 0) {
    GRANIT_PROFILE_DETAIL("forward.request_buffers");
    // 常量区以 vec4 结束，尾部可直接作为实例流。单缓冲超限时保留独立分配。
    auto acquire = [&](gpu::buffer_desc desc) {
      // 第三槽只缓存小批次。超限时布局仍随本次任务使用，缓冲走临时分配。
      if (storage && desc.size > storage->limit)
        storage.reset();
      if (storage) {
        if (storage->fits(desc)) {
          buffer = std::move(storage->buffer);
          cached_sky = std::move(storage->sky);
          storage->upload.reset();
          return;
        }
        storage->buffer.reset();
        storage->desc = desc;
      }
      buffer_request = d.request_buffer(desc);
    };
    using enum gpu::buffer_usage;
    const auto limit = d.limits().max_buffer_size;
    if (instances && uniform_bytes && uniform_bytes <= limit &&
        instances <= limit - uniform_bytes) {
      instance_offset = uniform_bytes;
      acquire({uniform_bytes + instances, uniform | vertex | copy_dst});
      return;
    }
    if (uniform_bytes)
      acquire({uniform_bytes, uniform | copy_dst});
    if (instances && !uniform_bytes)
      acquire({instances, vertex | copy_dst});
    else if (instances)
      instance_request = d.request_buffer({instances, vertex | copy_dst});
  }
};
material_result<opaque_request>
opaque_request::begin_lit(const gpu::device& d, std::span<const opaque_item> items,
                          gpu::texture_format format, const forward_lighting& lights,
                          gpu::shader_library library, std::string_view fragment,
                          lit_options options) {
  auto result = start(d, items, format, &lights, std::move(library), fragment, options.entry,
                      nullptr, 0, nullptr, options.uploads);
  if (result.ok() && result.value().lighting_)
    result.value().lighting_->request_buffers(d);
  return result;
}
material_result<opaque_request> opaque_request::start(
    const gpu::device& d, std::span<const opaque_item> items, gpu::texture_format format,
    const forward_lighting* lights, gpu::shader_library library, std::string_view fragment,
    std::string_view entry, const shadow_maps* images, std::uint32_t index,
    const environment_light* env, gpu::upload_policy uploads, detail::forward_pool* pool) {
  if (images) {
    if (!images->data_ || !lights || index >= forward_lighting::capacity ||
        float(index) >= lights->values()[0][3])
      return caors::unexpected{material_issue::invalid_parameter};
    auto& map = *images->data_;
    auto rows = lights->values();
    if (map.source != rows[1 + 4 * index] || map.direction != rows[2 + 4 * index] ||
        map.cone != rows[4 + 4 * index])
      return caors::unexpected{material_issue::incompatible};
    for (auto& image : map.views)
      if (!d.contains(image.ref()))
        return caors::unexpected{material_issue::device_mismatch};
  }
  bool sky = env && !lights;
  caors::vector<gpu::binding_layout> layout;
  if (images)
    layout.assign(std::begin(shadow_layout), std::end(shadow_layout));
  else if (lights)
    layout.assign(std::begin(lit_layout), std::end(lit_layout));
  if (env) {
    if (!env->map.data_ || !d.contains(env->map.data_->view.ref()))
      return caors::unexpected{material_issue::device_mismatch};
    if (env->sampling > environment_sampling::ambient_cube ||
        !(env->lux >= 0 && env->multiplier >= 0) || !std::isfinite(env->rotation_radians) ||
        !std::isfinite(env->lux * env->multiplier) || env->lux * env->multiplier > 1e20f)
      return caors::unexpected{material_issue::invalid_parameter};
    layout.insert(layout.end(), std::begin(env_layout), std::end(env_layout));
  }
  const bool depth = images && images->data_->comparison;
  auto cube = [&] {
    if (!env || !env->map.data_->cube_requested || sky)
      return forward_path::disabled;
    const auto& map = *env->map.data_;
    if (items.empty())
      return forward_path::empty_scene;
    if (env->sampling != environment_sampling::prefiltered)
      return forward_path::ambient_cube;
    if (map.uniform)
      return forward_path::uniform_environment;
    if (!map.linear)
      return forward_path::linear_atlas_unavailable;
    if (map.cubes[0].empty())
      return forward_path::binding_limit;
    if (!depth)
      return forward_path::depth_shadows_unavailable;
    if (std::ranges::any_of(
            items, [](const auto& item) { return item.surface.alpha() == alpha_mode::blend; }))
      return forward_path::blended;
    return detail::standard_stages(library, "mesh", "cube_ibl").fragment
               ? forward_path::enabled
               : forward_path::missing_program;
  }();
  if (depth) {
    fragment = "depth_ibl";
    if (cube == forward_path::enabled) {
      fragment = "cube_ibl";
      for (unsigned slot : {11u, 12u})
        layout.push_back({slot,
                          gpu::binding_kind::texture,
                          fragment_stage,
                          0,
                          false,
                          {gpu::view_dimension::cube}});
    }
    for (auto& field : layout)
      if (field.binding >= 3 && field.binding <= 6)
        field.sampling.sample_type = gpu::texture_sample_type::depth;
    layout.push_back({10,
                      gpu::binding_kind::sampler,
                      fragment_stage,
                      0,
                      false,
                      {.sampler = gpu::sampler_kind::comparison}});
  }
  std::span<const gpu::binding_layout> bindings = layout;

  std::string_view vertex = sky ? "sky_vertex" : (items.empty() ? "mesh" : items.front().vertex);
  auto pair = detail::standard_stages(library, vertex, fragment);
  auto* shader = pair.fragment;
  if (library.has_programs()) {
    for (auto& item : items)
      if (item.vertex != vertex ||
          detail::standard_stages(item.library, vertex, fragment).vertex != pair.vertex)
        return caors::unexpected{material_issue::incompatible};
  } else if (std::ranges::any_of(items, [](auto& item) { return item.library.has_programs(); }))
    return caors::unexpected{material_issue::incompatible};
  auto* info = shader ? shader->reflection.find(entry, fragment_stage) : nullptr;
  if (!info)
    return caors::unexpected{material_issue::incompatible};
  if (sky) {
    if (info->bindings.size() != std::size(env_layout) || info->members.size() != 1)
      return caors::unexpected{material_issue::incompatible};
    auto& m = info->members.front();
    if (m.group || m.binding != 7 || m.offset || m.size != 16 || m.alignment != 16 ||
        m.count != 6 || m.stride != 16)
      return caors::unexpected{material_issue::incompatible};
    for (auto& field : env_layout) {
      auto it = std::ranges::find(info->bindings, field.binding, &gpu::shader_binding::binding);
      if (it == info->bindings.end() || it->group || it->min_size != field.min_size ||
          it->kind != field.kind || it->visibility != field.visibility)
        return caors::unexpected{material_issue::incompatible};
    }
  } else if (lights ? (!compatible(*info, bindings) ||
                       d.binding_limits().max_uniform_binding_size < light_bytes)
                    : (!info->bindings.empty() || !info->members.empty()))
    return caors::unexpected{material_issue::incompatible};
  if (!gpu::is_color_format(format) &&
      !(format == gpu::texture_format::none && fragment == "depth_cast"))
    return caors::unexpected{material_issue::incompatible};
  auto result = initialize(d, format, uploads);
  if (result.ok()) {
    auto& paths = result.value().data_->paths;
    paths.cube_ibl = cube;
    if (images)
      paths.depth_shadows = depth ? forward_path::enabled : forward_path::depth_shadows_unavailable;
  }
  if (result.failed() || (items.empty() && !sky))
    return result;
  auto& out = result.value();
  auto& data = *out.data_;
  if (images)
    data.shadows = *images;
  for (auto& item : items) {
    if (!d.contains(item.surface.group()))
      return caors::unexpected{material_issue::device_mismatch};
    if (!standard_surface::matches(item.surface.definition()) || !item.vertices ||
        item.vertices % 3)
      return caors::unexpected{material_issue::incompatible};
  }
  out.lighting_ =
      std::make_shared<lighting_job>(d, lights, std::move(library), shader, info, bindings, images,
                                     index, env != nullptr, pool, uploads);
  if (env) {
    data.environment = *env;
    data.sky = sky;
    auto& job = *out.lighting_;
    auto n = env->map.data_->edge;
    job.environment_rows[0] = {float(n), env->lux * env->multiplier,
                               std::cos(env->rotation_radians), std::sin(env->rotation_radians)};
    job.environment_rows[1][0] = float(std::bit_width(n) - 1);
    // 最小面宽为 2，最大层级恒为正。负号标识线性图集。
    if (env->map.data_->linear)
      job.environment_rows[1][0] *= -1.f;
    auto& rows = job.environment_rows;
    rows[1][1] = env->map.data_->uniform ? 1.f : 0.f;
    if (env->sampling == environment_sampling::ambient_cube && !sky && !env->map.data_->uniform) {
      // 天空独用逆投影矩阵。物体程序复用这些行及第 1 行末尾，保持原有绑定布局。
      const auto& a = env->map.data_->axes;
      rows[1][1] = 2.f;
      rows[1][2] = a[4].x;
      rows[1][3] = a[4].y;
      rows[2] = {a[0], a[4].z};
      rows[3] = {a[1], a[5].x};
      rows[4] = {a[2], a[5].y};
      rows[5] = {a[3], a[5].z};
    }
    if (sky) {
      job.vertices.push_back({job.library, "sky_vertex", "main"});
      data.draws.push_back({{}, {}, 3});
    }
  }
  // 贴图材质在下方按实际输入选择混合入口，不能要求库同时提供纯色混合程序。
  if (lights && std::ranges::any_of(items, [](const auto& item) {
        return item.surface.alpha() == alpha_mode::blend &&
               required_inputs(item.surface.definition()) == forward_inputs::basic;
      })) {
    auto& job = *out.lighting_;
    auto blended = detail::standard_stages(job.library, vertex, caors::string(fragment) + "_blend");
    job.blend_vertex = blended.vertex;
    job.blended = blended.fragment;
    job.blend_entry = job.blended ? job.blended->reflection.find(entry, fragment_stage) : nullptr;
    if (!job.blend_entry || !compatible(*job.blend_entry, bindings))
      return caors::unexpected{material_issue::incompatible};
  }
  // 同一视图可混用纯色、基色贴图和完整 PBR。贴图变体按混合模式各解析一次。
  if (lights) {
    auto& job = *out.lighting_;
    for (const auto& item : items) {
      if (item.surface.definition().group_index() != 1)
        continue;
      if (vertex != "mesh" || entry != "main")
        return caors::unexpected{material_issue::incompatible};
      bool blend = item.surface.alpha() == alpha_mode::blend;
      auto definition = item.surface.definition();
      auto inputs = required_inputs(definition);
      auto& selected = job.select(inputs, blend);
      if (selected.entry)
        continue;
      auto prefix = inputs == forward_inputs::textured           ? "textured_"
                    : inputs == forward_inputs::mapped_no_normal ? "uv_"
                                                                 : "mapped_";
      auto name = caors::string(prefix) + caors::string(fragment);
      if (blend)
        name += "_blend";
      selected.stages = detail::standard_stages(
          job.library, inputs == forward_inputs::mapped ? "mapped_mesh" : "textured_mesh", name);
      if (!selected.stages.vertex || !selected.stages.fragment)
        return caors::unexpected{material_issue::incompatible};
      selected.entry = selected.stages.fragment->reflection.find(entry, fragment_stage);
      if (!selected.entry ||
          !compatible(*selected.entry, bindings, definition.resource_parameters()))
        return caors::unexpected{material_issue::incompatible};
    }
  }
  if (!lights && !sky && std::ranges::any_of(items, [](const auto& item) {
        return detail::sampled_mask(item.surface);
      })) {
    auto& masked = out.lighting_->masked_cast;
    masked.stages = detail::standard_stages(
        out.lighting_->library, "textured_mesh",
        format == gpu::texture_format::none ? "masked_depth_cast" : "masked_cast");
    masked.entry = detail::mask_entry(masked.stages);
    if (!masked.entry)
      return caors::unexpected{material_issue::incompatible};
  }
  out.lighting_->fragment_name = fragment;
  out.lighting_->paired_vertex = pair.vertex;
  for (auto& item : items) {
    out.lighting_->vertices.push_back(
        {item.library, caors::string(item.vertex), caors::string(item.entry)});
    data.materials.push_back(item.surface);
    data.draws.push_back({{}, {}, item.vertices});
  }
  return result;
}
material_result<opaque_request>
opaque_request::begin_scene(const gpu::device& d, const draw_list& list, gpu::texture_format format,
                            const forward_lighting& lights, const caors::math::mat4_t<float>& vp,
                            gpu::shader_library library, scene_options options) {
  return scene_impl(d, list, format, &lights, vp, std::move(library), options.vertex,
                    options.fragment, options.instance_budget, nullptr, 0, nullptr,
                    options.uploads);
}
material_result<opaque_request>
opaque_request::begin_shadowed_scene(const gpu::device& d, const draw_list& list,
                                     gpu::texture_format format, const forward_lighting& lights,
                                     const caors::math::mat4_t<float>& vp,
                                     gpu::shader_library library, const shadow_maps& maps,
                                     std::uint32_t index, shadowed_scene_options options) {
  return scene_impl(d, list, format, &lights, vp, std::move(library), "mesh", "shadowed",
                    options.instance_budget, &maps, index, nullptr, options.uploads);
}
material_result<opaque_request> opaque_request::begin_environment_scene(
    const gpu::device& d, const draw_list& list, gpu::texture_format format,
    const forward_lighting& lights, const caors::math::mat4_t<float>& vp,
    gpu::shader_library library, const environment_light& env, environment_scene_options options) {
  return scene_impl(d, list, format, &lights, vp, std::move(library), "mesh",
                    options.shadows ? "shadow_ibl" : "ibl", options.instance_budget,
                    options.shadows, options.light_index, &env, options.uploads);
}
material_result<opaque_request>
opaque_request::begin_sky(const gpu::device& d, gpu::texture_format format,
                          const caors::math::mat4_t<float>& vp, gpu::shader_library library,
                          const environment_light& env, sky_options options) {
  return sky_impl(d, format, vp, std::move(library), env, options, nullptr);
}
material_result<opaque_request>
opaque_request::sky_impl(const gpu::device& d, gpu::texture_format format,
                         const caors::math::mat4_t<float>& vp, gpu::shader_library library,
                         const environment_light& env, sky_options options,
                         detail::forward_pool* pool) {
  caors::math::mat4_t<float> inv{0.f};
  if (!caors::math::try_inverse(vp, inv))
    return caors::unexpected{material_issue::invalid_parameter};
  auto result = start(d, {}, format, nullptr, std::move(library), "sky", "main", nullptr, 0, &env,
                      options.uploads, pool);
  if (result.ok()) {
    result.value().lighting_->request_buffers(d);
    for (int c = 0; c < 4; ++c) {
      auto v = inv[c];
      if (!std::isfinite(v.x) || !std::isfinite(v.y) || !std::isfinite(v.z) || !std::isfinite(v.w))
        return caors::unexpected{material_issue::invalid_parameter};
      result.value().lighting_->environment_rows[2 + std::size_t(c)] = {v.x, v.y, v.z, v.w};
    }
  }
  return result;
}
material_result<opaque_request>
opaque_request::scene_impl(const gpu::device& d, const draw_list& list, gpu::texture_format format,
                           const forward_lighting* lights, const caors::math::mat4_t<float>& vp,
                           gpu::shader_library library, std::string_view vertex,
                           std::string_view fragment, std::size_t budget, const shadow_maps* images,
                           std::uint32_t index, const environment_light* env,
                           gpu::upload_policy uploads, std::span<const draw_batch> batches,
                           detail::forward_pool* pool, bool prepass) {
  constexpr std::uint32_t stride = 128;
  auto packets = list.packets();
  if (packets.size() > budget / stride)
    return caors::unexpected{material_issue::allocation_failed};
  // 保留不透明包的原顺序，只对混合部分进行稳定的从远到近排序。
  std::optional<draw_list> ordered;
  auto transparent = [](const draw_packet& p) { return p.binding.alpha() == alpha_mode::blend; };
  if (batches.empty() && lights && std::ranges::any_of(packets, transparent)) {
    ordered = list;
    auto& all = detail::draw_list_access::packets(*ordered);
    auto first =
        std::stable_partition(all.begin(), all.end(), [&](auto& p) { return !transparent(p); });
    auto depth = [&](const draw_packet& p) {
      auto v = vp * caors::math::vec4{p.center.x, p.center.y, p.center.z, 1};
      return v.w > 0 ? double(v.z) / v.w : 0.;
    };
    for (auto it = first; it != all.end(); ++it)
      if (!std::isfinite(depth(*it)))
        return caors::unexpected{material_issue::invalid_parameter};
    std::stable_sort(first, all.end(), [&](auto& a, auto& b) { return depth(a) > depth(b); });
    packets = ordered->packets();
  }
  // 预分批范围只在当前请求构造期间借用，不随异步上传保留。
  caors::vector<draw_batch> local;
  if (batches.empty() && !packets.empty()) {
    local = (ordered ? *ordered : list).batches(UINT32_MAX).value();
    batches = local;
  }
  caors::vector<opaque_item> items;
  items.reserve(batches.size());
  for (auto batch : batches) {
    auto& packet = packets[batch.first];
    auto& mesh = packet.part.source;
    if (!mesh.valid_for(d))
      return caors::unexpected{material_issue::device_mismatch};
    const auto inputs = lights ? required_inputs(packet.binding.definition())
                        : detail::sampled_mask(packet.binding) ? forward_inputs::textured
                                                               : forward_inputs::basic;
    if ((mesh.animation_frames() && inputs == forward_inputs::mapped &&
         !detail::animation_access::tangents(mesh)) ||
        check_forward_layout(mesh, inputs) != forward_layout_issue::none)
      return caors::unexpected{material_issue::incompatible};
    if (inputs != forward_inputs::basic) {
      auto needed = detail::requires_uv1(packet.binding, !lights);
      auto fields = mesh.attributes();
      auto second = std::ranges::find(fields, 4u, &vertex_attribute::location);
      if (!needed ||
          (*needed && (second == fields.end() || second->format != vertex_format::float2)))
        return caors::unexpected{material_issue::incompatible};
    }
    items.push_back({packet.binding, library, vertex, "main", packet.part.count});
  }
  auto result =
      start(d, items, format, lights, library, fragment, "main", images, index, env, uploads, pool);
  if (result.failed())
    return result;
  auto& out = result.value();
  if (prepass && lights) {
    auto& path = out.data_->paths.depth_prepass;
    if (packets.empty())
      path = forward_path::empty_scene;
    else if (std::ranges::any_of(
                 packets, [](const auto& p) { return p.binding.alpha() != alpha_mode::opaque; }))
      path = forward_path::non_opaque;
    else if (!detail::standard_stages(library, "mesh", "depth_cast").fragment)
      path = forward_path::missing_program;
    else
      path = forward_path::enabled;
    out.data_->prepass = path == forward_path::enabled;
  }
  if (packets.empty())
    return result;
  auto& job = *out.lighting_;
  job.request_buffers(d, packets.size() * stride);
  job.transforms.reserve(packets.size() * 8);
  // 每条记录按列写出，避免将宿主矩阵私有布局暴露给着色器。
  for (auto& packet : packets) {
    auto& w = packet.world;
    if (w[0][3] != 0 || w[1][3] != 0 || w[2][3] != 0 || w[3][3] != 1)
      return caors::unexpected{material_issue::incompatible};
    auto clip = vp * w;
    for (auto& matrix : {w, clip})
      for (int col = 0; col < 4; ++col) {
        auto v = matrix[col];
        if (!std::isfinite(v.x) || !std::isfinite(v.y) || !std::isfinite(v.z) ||
            !std::isfinite(v.w))
          return caors::unexpected{material_issue::incompatible};
        job.transforms.push_back({v.x, v.y, v.z, v.w});
      }
    // 裁剪矩阵已独立保存，世界矩阵固定末行可携带逐实例采样参数。
    if (packet.pose.size() || packet.animation) {
      auto sample = detail::skin_instance(packet);
      for (unsigned i = 0; i < 4; ++i)
        job.transforms[job.transforms.size() - 8 + i].w = sample[i];
    }
  }
  for (std::size_t i = 0; i < items.size(); ++i) {
    auto batch = batches[i];
    auto& part = packets[batch.first].part;
    auto& mesh = part.source;
    out.data_->meshes.push_back(mesh);
    auto& draw = out.data_->draws[i];
    auto& vs = job.vertices[i];
    auto& first = packets[batch.first];
    out.data_->poses.push_back(detail::vertex_binding(first));
    vs.raster = detail::surface_raster(first.binding.sidedness(), first.world);
    vs.fields.assign(mesh.attributes().begin(), mesh.attributes().end());
    if (lights ? required_inputs(first.binding.definition()) != forward_inputs::basic
               : detail::sampled_mask(first.binding)) {
      // 单坐标网格让额外输入复用 UV0，避免增加着色器变体。
      auto second = std::ranges::find(vs.fields, 4u, &vertex_attribute::location);
      if (second == vs.fields.end() || second->format != vertex_format::float2) {
        auto alias = *std::ranges::find(vs.fields, 2u, &vertex_attribute::location);
        alias.location = 4;
        if (second == vs.fields.end())
          vs.fields.push_back(alias);
        else
          *second = alias;
      }
    }
    for (auto& stream : mesh.streams()) {
      vs.streams.push_back({stream.stride, false});
      draw.streams.push_back({stream.buffer.ref(), stream.offset});
    }
    auto slot = static_cast<std::uint32_t>(vs.streams.size());
    vs.streams.push_back({stride, true});
    for (unsigned col = 0; col < 8; ++col)
      vs.fields.push_back({8 + col, slot, 16 * col, vertex_format::float4});
    draw.streams.push_back({job.buffer.ref(), job.instance_offset + batch.first * stride});
    if (auto* idx = mesh.indices())
      draw.indices = gpu::index_source{idx->buffer.ref(), idx->offset, idx->format};
    draw.vertices = mesh.vertex_count();
    draw.first = part.first;
    draw.count = part.count;
    draw.instances = batch.count;
  }
  return result;
}
std::optional<material_result<forward_opaque>> opaque_request::advance_async() {
  gpu::detail::device_borrow borrow(data_ ? data_->queue : gpu::queue{});
  return try_take(borrow.get());
}

void opaque_request::watch(gpu::detail::notification& node, bool attach) noexcept {
  auto* waiter = attach ? &node : nullptr;
  if (!lighting_) {
    detail::draw_access::watch(requests_[data_->pipelines.size()], waiter);
    return;
  }
  auto& job = *lighting_;
  using gpu::detail::async_access;
  if ((job.lights || data_->sky) && job.layout.empty())
    async_access::attach(job.layout_request, waiter);
  else if (job.buffer.empty())
    async_access::attach(job.buffer_request, waiter);
  else if (job.instance_request)
    async_access::attach(*job.instance_request, waiter);
  else if (!job.uploaded)
    async_access::watch_upload(data_->queue, job.upload, node, attach);
  else
    async_access::attach(job.view_group, waiter);
}

void opaque_request::set_surface_exposure(float exposure) {
  data_->direct = true;
  if (lighting_)
    lighting_->environment_rows[1][2] = exposure;
}
material_result<bool> opaque_request::prepare_buffers() {
  auto& job = *lighting_;
  if ((job.lights || data_->sky) && job.layout.empty()) {
    auto result = job.layout_request.try_take();
    if (!result)
      return false;
    if (result->failed())
      return caors::unexpected{material_issue::allocation_failed};
    job.layout = std::move(*result).value();
  }
  if (job.buffer.empty()) {
    auto result = job.buffer_request.try_take();
    if (!result)
      return false;
    if (result->failed())
      return caors::unexpected{material_issue::allocation_failed};
    job.buffer = std::move(*result).value();
    if (job.instance_offset || !job.uniform_bytes)
      for (auto& draw : data_->draws)
        draw.streams.back().buffer = job.buffer.ref();
  }
  if (job.instance_request) {
    auto result = job.instance_request->try_take();
    if (!result)
      return false;
    if (result->failed())
      return caors::unexpected{material_issue::allocation_failed};
    data_->instances = std::move(*result).value();
    for (auto& draw : data_->draws)
      draw.streams.back().buffer = data_->instances.ref();
    job.instance_request.reset();
  }
  return true;
}

material_result<bool> opaque_request::prepare_upload(const gpu::device& d, opaque_request* sky,
                                                     opaque_request* shadow) {
  GRANIT_PROFILE_DETAIL("forward.prepare_upload");
  if (!lighting_ || lighting_->upload)
    return true;
  auto ready = prepare_buffers();
  if (ready.failed() || !ready.value())
    return ready;
  // 只合并已就绪的请求。未就绪的天空或阴影仍可在各自推进时独立上传。
  opaque_request* parts[]{this, sky, shadow};
  auto encoder = d.create_command_encoder();
  if (encoder.failed())
    return caors::unexpected{material_issue::upload_failed};
  auto& commands = encoder.value();
  for (auto*& part : parts) {
    if (!part || !part->lighting_ || part->lighting_->upload) {
      part = nullptr;
      continue;
    }
    if (part != this) {
      auto available = part->prepare_buffers();
      if (available.failed())
        return caors::unexpected{available.error()};
      if (!available.value()) {
        part = nullptr;
        continue;
      }
    }
    auto& job = *part->lighting_;
    auto upload = [&](std::uint64_t offset, auto values) {
      return commands.upload_buffer(job.buffer.ref(), offset, std::as_bytes(values)).ok();
    };
    if ((job.lights && !upload(0, job.lights->values())) ||
        (job.maps && !upload(job.shadow_offset, std::span(job.constants))) ||
        (part->data_->environment && !upload(job.env_offset, std::span(job.environment_rows))))
      return caors::unexpected{material_issue::upload_failed};
    if (!job.transforms.empty()) {
      auto target = job.instance_offset || !job.uniform_bytes ? job.buffer.ref()
                                                              : part->data_->instances.ref();
      if (commands
              .upload_buffer(target, job.instance_offset, std::as_bytes(std::span(job.transforms)))
              .failed())
        return caors::unexpected{material_issue::upload_failed};
    }
  }
  auto cmd = std::move(encoder).value().finish();
  if (cmd.failed())
    return caors::unexpected{material_issue::upload_failed};
  auto sent = data_->queue.submit(cmd.value());
  if (sent.retry_after_poll())
    return false;
  if (!sent.accepted())
    return caors::unexpected{material_issue::upload_failed};
  // 队列接纳后才发布同一张完成票据，重试时不会漏传其中一项。
  for (auto* part : parts)
    if (part)
      part->lighting_->upload = sent.observer;
  return true;
}

material_result<bool> opaque_request::prepare_lighting(const gpu::device& d) {
  auto ready = prepare_upload(d);
  if (ready.failed() || !ready.value())
    return ready;
  auto& job = *lighting_;
  if (!job.bindings_started) {
    GRANIT_PROFILE_DETAIL("forward.bindings");
    job.bindings_started = true;
    // 各绘制共享同一份光照上传，已发布材质不因相机或灯光变化重新打包。
    if (!job.cached_sky.empty()) {
      data_->view_group = std::move(job.cached_sky);
      data_->draws.front().inputs = rg::draw_bindings{data_->view_group.ref()};
    } else if (job.lights || data_->sky) {
      caors::vector<gpu::binding> entries;
      if (job.lights)
        entries.emplace_back(1, job.buffer.ref(), 0, light_bytes);
      if (job.maps) {
        entries.emplace_back(2, job.buffer.ref(), job.shadow_offset, sizeof(job.constants));
        auto& views = job.maps->data_->views;
        for (unsigned j = 0; j < 4; ++j)
          entries.emplace_back(3 + j, views[j < views.size() ? j : 0].ref());
      }
      if (data_->environment) {
        entries.emplace_back(7, job.buffer.ref(), job.env_offset, sizeof(job.environment_rows));
        entries.emplace_back(8, data_->environment->map.data_->view.ref());
        entries.emplace_back(9, data_->environment->map.data_->sampler.ref());
        if (job.fragment_name == "cube_ibl") {
          auto& cubes = data_->environment->map.data_->cubes;
          entries.emplace_back(11, cubes[0].ref());
          entries.emplace_back(12, cubes[1].ref());
        }
      }
      {
        if (job.maps && job.maps->data_->comparison)
          entries.emplace_back(10, job.maps->data_->comparison->ref());
        GRANIT_PROFILE_DETAIL("forward.request_group");
        job.view_group = d.request_bind_group(job.layout.ref(), entries);
      }
    }
    // 只在本次准备内借用程序与顶点布局。格式、天空和深度策略在同一请求内固定。
    struct pipeline_key {
      const gpu::shader_artifact *vertex, *fragment;
      const gpu::reflected_entry* entry;
      const lighting_job::vertex_source* source;
      std::array<gpu::bind_group_layout_ref, 3> groups;
      std::array<gpu::pipeline_constant, 5> constants;
      std::size_t group_count, count;
      bool blend;
      bool operator==(const pipeline_key& b) const {
        return vertex == b.vertex && fragment == b.fragment && entry == b.entry &&
               groups == b.groups && group_count == b.group_count && count == b.count &&
               constants == b.constants && blend == b.blend && source->raster == b.source->raster &&
               source->entry == b.source->entry && source->streams == b.source->streams &&
               source->fields == b.source->fields;
      }
    };
    std::array<pipeline_key, 8> recent{};
    data_->pipeline_indices.reserve(job.vertices.size());
    for (std::size_t i = 0; i < job.vertices.size(); ++i) {
      std::optional<material> m;
      if (!data_->sky)
        m = data_->materials[i];
      auto& vs = job.vertices[i];
      gpu::bind_group_layout_ref layouts[] = {job.layout.ref(),
                                              m ? m->layout() : gpu::bind_group_layout_ref{}};
      bool blend = job.lights && m && m->alpha() == alpha_mode::blend;
      auto* vertex = job.library.has_programs() ? (blend ? job.blend_vertex : job.paired_vertex)
                                                : vs.library.find(vs.vertex);
      auto* fragment = blend ? job.blended : job.shader;
      auto* entry = blend ? job.blend_entry : job.entry;
      if (job.lights && m->definition().group_index() == 1) {
        auto& selected = job.select(required_inputs(m->definition()), blend);
        vertex = selected.stages.vertex;
        fragment = selected.stages.fragment;
        entry = selected.entry;
      }
      auto layout = job.layout.ref();
      bool masked = m && detail::sampled_mask(*m);
      if (!job.lights && masked) {
        vertex = job.masked_cast.stages.vertex;
        fragment = job.masked_cast.stages.fragment;
        entry = job.masked_cast.entry;
        layout = m->layout();
        data_->draws[i].inputs = rg::draw_bindings{m->group()};
      }
      auto pose = data_->poses.empty() ? joint_palette{} : data_->poses[i];
      std::array<gpu::bind_group_layout_ref, 3> groups{};
      std::size_t group_count = 0;
      if (job.lights) {
        groups[group_count++] = layouts[0];
        groups[group_count++] = layouts[1];
      }
      if (pose.size()) {
        if (vs.vertex != "mesh" || vs.entry != "main" || !d.contains(pose.group()))
          return caors::unexpected{material_issue::incompatible};
        auto inputs = required_inputs(m->definition());
        std::string_view skin_vertex = inputs == forward_inputs::basic    ? "skin_mesh"
                                       : inputs == forward_inputs::mapped ? "skin_mapped_mesh"
                                                                          : "skin_textured_mesh";
        caors::string name = inputs == forward_inputs::basic      ? ""
                             : inputs == forward_inputs::mapped   ? "mapped_"
                             : inputs == forward_inputs::textured ? "textured_"
                                                                  : "uv_";
        name += job.fragment_name;
        // 透明度由片元专用常量控制，蒙皮共用同一程序。
        if (!job.lights) {
          skin_vertex = masked ? "skin_masked_cast" : "skin_cast";
          name = masked ? (data_->format == gpu::texture_format::none ? "masked_depth_cast"
                                                                      : "masked_cast")
                        : job.fragment_name;
          if (masked)
            groups[group_count++] = layout;
          data_->draws[i].inputs = masked ? rg::draw_bindings{m->group(), pose.group()}
                                          : rg::draw_bindings{pose.group()};
        }
        if (data_->meshes[i].animation_frames()) {
          if (!job.lights)
            skin_vertex = masked ? "vat_masked_cast" : "vat_cast";
          else
            skin_vertex = inputs == forward_inputs::basic    ? "vat_mesh"
                          : inputs == forward_inputs::mapped ? "vat_mapped_mesh"
                                                             : "vat_textured_mesh";
        }
        auto pair = detail::standard_stages(job.library, skin_vertex, name);
        vertex = pair.vertex;
        fragment = pair.fragment;
        entry = fragment ? fragment->reflection.find("main", fragment_stage) : nullptr;
        if (!entry || !vertex)
          return caors::unexpected{material_issue::incompatible};
        groups[group_count++] = pose.layout();
      }
      // 按目标反射取编号。自定义片元没有此常量时保持其独立的 Alpha 实现。
      auto alpha = masked ? entry->specialize("granit_mask", 1)
                          : entry->specialize("granit_blend", blend ? 1 : 0);
      if (job.lights && masked && !alpha)
        return caors::unexpected{material_issue::incompatible};
      std::array<gpu::pipeline_constant, 5> constants{};
      std::size_t count = 0;
      if (job.lights && alpha)
        constants[count++] = *alpha;
      if (job.lights && m && m->sidedness() == surface_sidedness::double_sided) {
        auto face = entry->specialize("granit_double_sided", 1);
        if (!face)
          return caors::unexpected{material_issue::incompatible};
        constants[count++] = *face;
      }
      if (data_->environment && data_->environment->map.data_->linear &&
          data_->environment->map.data_->edge > 2) {
        auto edge = entry->specialize("granit_linear_edge", data_->environment->map.data_->edge);
        if (!edge)
          return caors::unexpected{material_issue::incompatible};
        constants[count++] = *edge;
      }
      if (job.lights && data_->environment && data_->environment->map.data_->linear &&
          data_->environment->sampling == environment_sampling::prefiltered) {
        const auto& rows = job.lights->values();
        if (rows[0][3] == 1.f && rows[1][3] == 0.f) {
          if (auto sun = entry->specialize("granit_sun_small_ibl", 1))
            constants[count++] = *sun;
        }
      }
      if (data_->direct) {
        auto flag = entry->specialize("granit_direct_surface", 1);
        if (!flag)
          return caors::unexpected{material_issue::incompatible};
        constants[count++] = *flag;
      }
      gpu::graphics_specialization specialization{};
      gpu::pipeline_constant far_depth{};
      if (data_->sky && vertex) {
        auto* info = vertex->reflection.find(vs.entry, gpu::shader_stage::vertex);
        if (auto value = info ? info->specialize("granit_sky_far", 1) : std::nullopt) {
          far_depth = *value;
          specialization.vertex = {&far_depth, 1};
          data_->far_sky = true;
        }
      }
      specialization.fragment = std::span(constants).first(count);
      if (m && vs.streams.empty() && m->sidedness() == surface_sidedness::single_sided)
        vs.raster.cull = gpu::cull_mode::back;
      if (!group_count && !entry->bindings.empty())
        groups[0] = layout;
      pipeline_key key{vertex, fragment, entry, &vs, groups, constants, group_count, count, blend};
      // 每份颜色管线与其预处理管线成对存储，近期缓存只索引颜色管线。
      const std::size_t step = data_->prepass ? 2 : 1;
      auto end = requests_.size() / step;
      auto match = end;
      for (auto j = end; j && end - j < recent.size(); --j)
        if (recent[(j - 1) % recent.size()] == key) {
          match = j - 1;
          break;
        }
      if (match != end) {
        data_->pipeline_indices.push_back(match * step);
        continue;
      }
      GRANIT_PROFILE_DETAIL("forward.request_pipeline");
      recent[end % recent.size()] = key;
      data_->pipeline_indices.push_back(end * step);
      auto request = detail::draw_access::prepare(
          d, m, vertex, vs.entry, data_->format,
          {data_->far_sky ? gpu::compare_mode::equal : gpu::compare_mode::less,
           !data_->sky && !blend},
          layout, *fragment, *entry, {vs.streams, vs.fields},
          blend ? gpu::blend_mode::source_over : gpu::blend_mode::replace,
          std::span(groups).first(group_count), specialization, vs.raster);
      if (request.failed())
        return caors::unexpected{request.error()};
      requests_.push_back(std::move(request).value());
      if (data_->prepass) {
        auto pair = detail::standard_stages(job.library, "mesh", "depth_cast");
        auto* depth_entry = pair.fragment->reflection.find("main", fragment_stage);
        if (!depth_entry)
          return caors::unexpected{material_issue::incompatible};
        // 预写只提供保守上界。颜色阶段仍以严格小于写入真实深度，等深时先画者获胜。
        auto bound = vs.raster;
        bound.bias.constant = 2;
        auto early = detail::draw_access::prepare(
            d, m, vertex, vs.entry, gpu::texture_format::none, {gpu::compare_mode::less, true},
            layout, *pair.fragment, *depth_entry, {vs.streams, vs.fields}, gpu::blend_mode::replace,
            std::span(groups).first(group_count), {}, bound);
        if (early.failed())
          return caors::unexpected{early.error()};
        requests_.push_back(std::move(early).value());
      }
    }
  }
  auto done = job.upload->status();
  if (!done && uploads_ == gpu::upload_policy::completed)
    return false;
  if (done && done->failed())
    return caors::unexpected{material_issue::upload_failed};
  job.uploaded = true;
  if ((job.lights || data_->sky) && data_->view_group.empty()) {
    auto group = job.view_group.try_take();
    if (!group)
      return false;
    if (group->failed())
      return caors::unexpected{material_issue::invalid_resource};
    data_->view_group = std::move(*group).value();
    auto view = data_->view_group.ref();
    for (std::size_t i = 0; i < data_->draws.size(); ++i) {
      if (!data_->poses.empty() && data_->poses[i].size()) {
        gpu::bind_group_ref refs[]{view, data_->materials[i].group(), data_->poses[i].group()};
        data_->draws[i].inputs = rg::draw_bindings{refs};
      } else
        data_->draws[i].inputs = data_->sky ? rg::draw_bindings{view}
                                            : rg::draw_bindings{view, data_->materials[i].group()};
    }
  }
  return true;
}
material_result<opaque_request> opaque_request::initialize(const gpu::device& device,
                                                           gpu::texture_format format,
                                                           gpu::upload_policy uploads) {
  if (device.default_queue().check(device, gpu::queue_operation::graphics).failed())
    return caors::unexpected{material_issue::incompatible};
  opaque_request result;
  result.uploads_ = uploads;
  result.data_ = std::make_shared<forward_opaque::data>();
  result.data_->format = format;
  result.data_->queue = device.default_queue();
  return result;
}
material_result<opaque_request> opaque_request::begin(const gpu::device& device,
                                                      std::span<const opaque_item> items,
                                                      gpu::texture_format format,
                                                      opaque_options options) {
  if (!gpu::is_color_format(format))
    return caors::unexpected{material_issue::incompatible};
  auto ready = initialize(device, format, options.uploads);
  if (ready.failed())
    return caors::unexpected{ready.error()};
  auto result = std::move(ready).value();
  auto& data = *result.data_;
  data.pipelines.reserve(items.size());
  for (auto& item : items) {
    if (!standard_surface::matches(item.surface.definition()) || !item.vertices ||
        item.vertices % 3)
      return caors::unexpected{material_issue::incompatible};
    const gpu::depth_state depth{gpu::compare_mode::less, true};
    const bool paired = !item.library && item.vertex.empty() && item.entry == "main";
    auto request = paired ? draw_pipeline_request::begin(device, item.surface, format, depth)
                          : draw_pipeline_request::begin(device, item.surface, item.library,
                                                         item.vertex, item.entry, format, depth);
    if (request.failed())
      return caors::unexpected{request.error()};
    result.requests_.push_back(std::move(request).value());
    data.materials.push_back(item.surface);
    data.draws.push_back({{}, item.surface.group(), item.vertices});
  }
  return result;
}
std::optional<material_result<forward_opaque>> opaque_request::try_take(const gpu::device& d) {
  if (!data_)
    return caors::unexpected{material_issue::stale};
  if (data_->queue.check(d, gpu::queue_operation::graphics).failed()) {
    lighting_.reset();
    requests_.clear();
    data_.reset();
    return caors::unexpected{material_issue::device_mismatch};
  }
  if (lighting_) {
    auto ready = prepare_lighting(d);
    if (ready.failed()) {
      lighting_.reset();
      requests_.clear();
      data_.reset();
      return caors::unexpected{ready.error()};
    }
    if (!ready.value())
      return std::nullopt;
    // 绑定组只保活原生资源，实例流还需要可用于后续录制的公开身份。
    if (auto& slot = lighting_->storage) {
      slot->layout = std::move(lighting_->layout);
      slot->buffer = std::move(lighting_->buffer);
      if (data_->sky) {
        slot->sky = std::move(data_->view_group);
        slot->upload = lighting_->upload;
      }
      data_->storage = std::move(slot);
    } else if (lighting_->instance_offset || !lighting_->uniform_bytes)
      data_->instances = std::move(lighting_->buffer);
    lighting_.reset();
  }
  while (data_->pipelines.size() < requests_.size()) {
    auto i = data_->pipelines.size();
    auto pipeline = requests_[i].try_take(d);
    if (!pipeline)
      return std::nullopt;
    if (pipeline->failed()) {
      requests_.clear();
      data_.reset();
      return caors::unexpected{pipeline->error()};
    }
    data_->pipelines.push_back(std::move(*pipeline).value());
  }
  for (std::size_t i = 0; i < data_->draws.size(); ++i) {
    auto index = data_->pipeline_indices.empty() ? i : data_->pipeline_indices[i];
    data_->draws[i].pipeline = data_->pipelines[index].ref();
    if (data_->prepass) {
      data_->early.push_back(data_->draws[i]);
      data_->early.back().pipeline = data_->pipelines[index + 1].ref();
    }
  }
  requests_.clear();
  return forward_opaque(std::move(data_));
}
material_result<forward_opaque> forward_opaque::with_sky(const gpu::device& d,
                                                         const forward_opaque& sky) const {
  if (!data_ || !sky.data_ || data_->sky || data_->background || !sky.data_->sky ||
      data_->format != sky.data_->format)
    return caors::unexpected{material_issue::incompatible};
  if (data_->queue.check(d, gpu::queue_operation::graphics).failed() ||
      sky.data_->queue.check(d, gpu::queue_operation::graphics).failed())
    return caors::unexpected{material_issue::device_mismatch};
  if (data_->environment) {
    auto& a = *data_->environment;
    auto& b = *sky.data_->environment;
    if (a.map.data_ != b.map.data_ || a.lux != b.lux || a.multiplier != b.multiplier ||
        a.rotation_radians != b.rotation_radians)
      return caors::unexpected{material_issue::incompatible};
  }
  auto result = std::make_shared<data>();
  result->queue = data_->queue;
  result->format = data_->format;
  result->direct = data_->direct;
  result->paths = data_->paths;
  result->foreground = data_;
  result->background = sky.data_;
  result->shadows = data_->shadows;
  // 旧归档仍先画天空。新归档只填充深度清除值，透明物体仍需在天空之后混合。
  std::size_t split = 0;
  if (sky.data_->far_sky) {
    while (split < data_->materials.size() && data_->materials[split].alpha() != alpha_mode::blend)
      ++split;
  }
  result->draws = data_->draws;
  result->draws.insert(result->draws.begin() + split, sky.data_->draws.begin(),
                       sky.data_->draws.end());
  return forward_opaque(std::move(result));
}
key<rg::version> forward_opaque::color() const noexcept { return data_->color; }
key<rg::version> forward_opaque::depth() const noexcept { return data_->depth; }
forward_recipe forward_recipe::present(const forward_opaque& scene) {
  forward_recipe recipe;
  recipe.paths_ = scene.data_->paths;
  recipe.direct_ = scene;
  recipe.depth = scene.depth();
  if (scene.data_->shadows)
    recipe.definition.add(requirement::required,
                          [maps = *scene.data_->shadows](const gpu::device&) { return maps; });
  recipe.definition.add(requirement::required, [scene](const gpu::device&) { return scene; });
  return recipe;
}
material_result<pipeline_definition> forward_recipe::direct_readback() const {
  if (!direct_)
    return caors::unexpected{material_issue::incompatible};
  auto scene = *direct_;
  scene.capture_ = true;
  auto replay = present(scene);
  replay.definition.add_texture_readback("direct.readback", scene.color());
  return std::move(replay.definition);
}
material_result<forward_recipe> forward_recipe::compose(const forward_opaque& scene,
                                                        const post_filter& tone,
                                                        manual_exposure exposure,
                                                        std::span<const post_filter> filters) {
  if (!scene.data_ || scene.data_->format != gpu::texture_format::rgba16_float)
    return caors::unexpected{material_issue::incompatible};
  auto mapped = tone.apply(scene.color(), exposure);
  if (mapped.failed())
    return caors::unexpected{mapped.error()};
  forward_recipe recipe;
  recipe.paths_ = scene.data_->paths;
  recipe.hdr = scene.color();
  recipe.depth = scene.depth();
  recipe.color = mapped.value().color();
  auto add = [&](const auto& feature) {
    recipe.definition.add(requirement::required, [feature](const gpu::device&) { return feature; });
  };
  if (scene.data_->shadows)
    add(*scene.data_->shadows);
  add(scene);
  add(mapped.value());
  if (filters.empty())
    recipe.mapping_ = mapped.value();
  for (std::size_t i = 0; i < filters.size(); ++i) {
    if (filters[i].encodes_srgb() && i + 1 != filters.size())
      return caors::unexpected{material_issue::incompatible};
    auto next = filters[i].apply(recipe.color);
    if (next.failed())
      return caors::unexpected{next.error()};
    recipe.color = next.value().color();
    add(next.value());
  }
  return recipe;
}
readiness forward_opaque::prepare(const feature_input& input) const noexcept {
  if (data_->shadows && data_->shadows->outputs(input.inputs).empty())
    return readiness::missing_input;
  return input.current.format ==
                     (data_->direct ? gpu::texture_format::rgba16_float : data_->format) &&
                 data_->queue.check(input.device, gpu::queue_operation::graphics).ok()
             ? readiness::ready
             : readiness::unavailable;
}
bool forward_opaque::build(const feature_input& ctx, blackboard& board, rg::builder& graph) const {
  auto pass = graph.add_pass("opaque");
  if (pass.failed())
    return false;
  if (data_->shadows) {
    auto versions = data_->shadows->outputs(board);
    if (versions.empty())
      return false;
    for (auto v : versions)
      if (graph.read(pass.value(), v).failed())
        return false;
  }
  auto output = [&](std::string_view name, gpu::texture_format format,
                    gpu::texture_usage usage) -> caors::result<rg::version, rg::issue> {
    auto target =
        graph.create_texture(name, {ctx.current.width, ctx.current.height, 1, 1, format, usage});
    if (target.failed())
      return caors::unexpected{target.error()};
    return graph.write(pass.value(), target.value(), rg::write_mode::discard, {},
                       rg::coverage::full);
  };
  if (data_->direct && !capture_) {
    auto z = output("opaque.depth", gpu::texture_format::depth32_float,
                    gpu::texture_usage::render_attachment);
    if (z.failed() || !board.put(depth(), z.value()) || graph.side_effect(pass.value()).failed())
      return false;
    return graph
        .record(pass.value(), z.value(),
                [data = data_](const auto& depth_out, rg::recorder& r) {
                  r.draw_surface(depth_out, data->draws, data->foreground->early);
                })
        .ok();
  }
  auto c = output("opaque.color", data_->format,
                  gpu::texture_usage::render_attachment | gpu::texture_usage::copy_src |
                      gpu::texture_usage::sampled);
  auto z = output("opaque.depth", gpu::texture_format::depth32_float,
                  gpu::texture_usage::render_attachment);
  if (c.failed() || z.failed() || !board.put(color(), c.value()) || !board.put(depth(), z.value()))
    return false;
  return record(graph, pass.value(), c.value(), z.value());
}
bool forward_opaque::record(rg::builder& graph, rg::pass pass,
                            std::optional<rg::version> color_output,
                            rg::version depth_output) const {
  return graph
      .record(pass, std::pair{color_output, depth_output},
              [data = data_](const auto& outputs, rg::recorder& r) {
                const auto& scene = data->foreground ? *data->foreground : *data;
                if (outputs.first && !scene.early.empty())
                  r.draw_prepassed(*outputs.first, outputs.second, scene.early, data->draws);
                else if (outputs.first)
                  r.draw_opaque(*outputs.first, outputs.second, data->draws);
                else
                  r.draw_depth(outputs.second, data->draws);
              })
      .ok();
}
} // namespace granit::rendering
