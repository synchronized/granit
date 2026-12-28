// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include "model.h"
#include "transfer.h"
#include "viewer_decoder.h"
#include <caors/containers/vector.h>
#include <granit/standard/environment/environment.h>
#define CGLTF_IMPLEMENTATION
#include <algorithm>
#include <cgltf.h>
#include <cmath>
#include <memory>
#include <numbers>
#include <stb_image.h>
#include <stdexcept>
#include <string_view>

namespace viewer {
namespace rd = granit::rendering;
namespace {
void require(bool ok) {
  if (!ok)
    throw std::runtime_error("无效或不支持的静态 glTF 网格");
}
namespace gpu = granit::gpu;
gpu::address_mode address(cgltf_wrap_mode mode) {
  switch (mode) {
  case cgltf_wrap_mode_repeat:
    return gpu::address_mode::repeat;
  case cgltf_wrap_mode_mirrored_repeat:
    return gpu::address_mode::mirror_repeat;
  case cgltf_wrap_mode_clamp_to_edge:
    return gpu::address_mode::clamp_to_edge;
  default:
    throw std::runtime_error("无效的 glTF 采样器 wrapS 或 wrapT");
  }
}
gpu::sampler_desc sampling(const cgltf_sampler* sampler) {
  using enum gpu::filter_mode;
  gpu::sampler_desc desc;
  desc.address_u = sampler ? address(sampler->wrap_s) : gpu::address_mode::repeat;
  desc.address_v = sampler ? address(sampler->wrap_t) : gpu::address_mode::repeat;
  switch (sampler ? sampler->mag_filter : cgltf_filter_type_undefined) {
  case cgltf_filter_type_undefined:
  case cgltf_filter_type_linear:
    desc.mag_filter = linear;
    break;
  case cgltf_filter_type_nearest:
    desc.mag_filter = nearest;
    break;
  default:
    throw std::runtime_error("无效的 glTF 采样器 magFilter");
  }
  auto minification = sampler ? sampler->min_filter : cgltf_filter_type_undefined;
  switch (minification) {
  case cgltf_filter_type_undefined:
  case cgltf_filter_type_nearest:
  case cgltf_filter_type_linear:
    // 保留正 LOD 以免 Vulkan 在缩小时改用放大过滤器。
    desc.max_lod = .25f;
    desc.min_filter = minification == cgltf_filter_type_nearest ? nearest : linear;
    break;
  case cgltf_filter_type_nearest_mipmap_nearest:
  case cgltf_filter_type_linear_mipmap_nearest:
    desc.min_filter = minification == cgltf_filter_type_nearest_mipmap_nearest ? nearest : linear;
    break;
  case cgltf_filter_type_nearest_mipmap_linear:
  case cgltf_filter_type_linear_mipmap_linear:
    desc.min_filter = minification == cgltf_filter_type_nearest_mipmap_linear ? nearest : linear;
    desc.mip_filter = linear;
    break;
  default:
    throw std::runtime_error("无效的 glTF 采样器 minFilter");
  }
  return desc;
}
}
// 按标准环境的 +X、-X、+Y、-Y、+Z、-Z 顺序采样线性辐亮度。
caors::vector<caors::vec3> load_environment(std::span<const std::byte> bytes, unsigned edge) {
  int w = 0, h = 0;
  const auto* input = reinterpret_cast<const unsigned char*>(bytes.data());
  if (bytes.empty() || bytes.size() > INT_MAX ||
      !stbi_is_hdr_from_memory(input, static_cast<int>(bytes.size())))
    throw std::runtime_error("需要 Radiance HDR 环境图");
  std::unique_ptr<float, decltype(&stbi_image_free)> data(
      stbi_loadf_from_memory(input, static_cast<int>(bytes.size()), &w, &h, nullptr, 3),
      stbi_image_free);
  if (!data || w != 2 * h || h <= 0 || !edge || edge > 1024)
    throw std::runtime_error("无效的 2:1 HDR 环境图");
  caors::vector<caors::vec3> result(6 * edge * edge);
  for (unsigned y = 0; y < edge; ++y)
    for (unsigned x = 0; x < edge; ++x) {
      float u = (2.f * x + 1) / edge - 1, v = (2.f * y + 1) / edge - 1;
      caors::vec3 rays[] = {{1, -v, -u}, {-1, -v, u}, {u, 1, v},
                            {u, -1, -v}, {u, -v, 1},  {-u, -v, -1}};
      for (unsigned f = 0; f < 6; ++f) {
        auto ray = rays[f];
        constexpr float pi = std::numbers::pi_v<float>;
        auto col = int((.5f + std::atan2(ray.z, ray.x) / (2 * pi)) * w) % w;
        auto row =
            std::clamp(int((.5f - std::atan2(ray.y, std::hypot(ray.x, ray.z)) / pi) * h), 0, h - 1);
        auto rgb = data.get() + 3 * (row * w + col);
        result[(f * edge + y) * edge + x] = {rgb[0], rgb[1], rgb[2]};
      }
    }
  return result;
}

namespace {
caors::string relative_file(const char* reference) {
  caors::string uri(reference);
  require(!uri.empty() && uri.find(':') == caors::string::npos);
  uri.resize(cgltf_decode_uri(uri.data()));
  require(!uri.empty() && uri.find(char{}) == caors::string::npos);
  return uri;
}

struct decoded_part : part_data {
  caors::vector<vertex> vertices;
  caors::vector<std::uint32_t> indices;
  caors::vector<std::array<float, 2>> uv1;
};
caors::vector<decoded_part> extract(cgltf_data* raw) {
  require(cgltf_validate(raw) == cgltf_result_success);
  for (size_t i = 0; i < raw->extensions_required_count; ++i)
    if (std::string_view(raw->extensions_required[i]) != "KHR_texture_transform")
      throw std::runtime_error("不支持的 glTF 必需扩展");
  caors::vector<std::shared_ptr<image>> images(raw->images_count);
  auto texture = [&](const cgltf_texture_view& slot, rd::surface_uv& uv) -> texture_slot {
    if (!slot.texture)
      return {};
    auto* source = slot.texture->image;
    require(source);
    // 坐标属于贴图引用。同一图像的不同用途可选择不同坐标集。
    const auto& transform = slot.transform;
    auto index = slot.has_transform && transform.has_texcoord ? transform.texcoord : slot.texcoord;
    if (index != 0 && index != 1)
      throw std::runtime_error("仅支持 TEXCOORD_0 和 TEXCOORD_1");
    uv.set = index ? rd::surface_uv_set::uv1 : rd::surface_uv_set::uv0;
    if (slot.has_transform) {
      uv.offset = {transform.offset[0], transform.offset[1]};
      uv.scale = {transform.scale[0], transform.scale[1]};
      uv.rotation = transform.rotation;
    }
    auto desc = sampling(slot.texture->sampler);
    auto& result = images[cgltf_image_index(raw, source)];
    if (result)
      return {result, desc};
    result = std::make_shared<image>();
    if (auto* view = source->buffer_view) {
      auto* start = cgltf_buffer_view_data(view);
      require(!source->uri && start && view->size && view->size <= INT_MAX);
      result->encoded.assign(start, start + view->size);
    } else {
      require(source->uri);
      result->path = relative_file(source->uri);
    }
    return {result, desc};
  };
  caors::vector<decoded_part> parts;
  float low[3]{INFINITY, INFINITY, INFINITY}, high[3]{-INFINITY, -INFINITY, -INFINITY};
  auto* scene = raw->scene ? raw->scene : raw->scenes;
  require(raw->scenes_count > 0 && scene->nodes_count > 0);
  for (size_t n = 0; n < raw->nodes_count; ++n) {
    auto* node = &raw->nodes[n];
    if (!node->mesh)
      continue;
    auto* root = node;
    while (root->parent)
      root = root->parent;
    if (std::find(scene->nodes, scene->nodes + scene->nodes_count, root) ==
        scene->nodes + scene->nodes_count)
      continue;
    require(!node->skin);
    for (size_t k = 0; k < node->mesh->primitives_count; k++) {
      auto& prim = node->mesh->primitives[k];
      require(prim.type == cgltf_primitive_type_triangles && !prim.targets_count);
      auto* pos = cgltf_find_accessor(&prim, cgltf_attribute_type_position, 0);
      auto* normal = cgltf_find_accessor(&prim, cgltf_attribute_type_normal, 0);
      require(pos && normal && pos->type == cgltf_type_vec3 && normal->type == cgltf_type_vec3 &&
              pos->count == normal->count && pos->count && pos->count <= UINT32_MAX);
      auto& out = parts.emplace_back();
      auto& m = out.world;
      cgltf_node_transform_world(node, m.data());
      if (auto* mat = prim.material) {
        if (mat->alpha_mode == cgltf_alpha_mode_mask) {
          if (!std::isfinite(mat->alpha_cutoff) || mat->alpha_cutoff < 0 || mat->alpha_cutoff > 1)
            throw std::runtime_error("标准遮罩要求 alphaCutoff 位于 [0, 1]");
          out.alpha = rd::alpha_mode::mask;
          out.cutoff = mat->alpha_cutoff;
        } else if (mat->alpha_mode == cgltf_alpha_mode_blend)
          out.alpha = rd::alpha_mode::blend;
        if (mat->double_sided)
          out.sides = rd::surface_sidedness::double_sided;
        auto& p = mat->pbr_metallic_roughness;
        auto& rgba = p.base_color_factor;
        out.color = {rgba[0], rgba[1], rgba[2], rgba[3]};
        out.metallic = p.metallic_factor;
        out.roughness = p.roughness_factor;
        out.textures = {texture(p.base_color_texture, out.uv.base_color),
                        texture(p.metallic_roughness_texture, out.uv.metallic_roughness),
                        texture(mat->normal_texture, out.uv.normal),
                        texture(mat->occlusion_texture, out.uv.occlusion),
                        texture(mat->emissive_texture, out.uv.emission)};
        out.emission = {mat->emissive_factor[0], mat->emissive_factor[1], mat->emissive_factor[2]};
        if (out.textures.normal)
          out.normal_scale = mat->normal_texture.scale;
        if (out.textures.occlusion)
          out.occlusion = mat->occlusion_texture.scale;
      }
      auto* uv = cgltf_find_accessor(&prim, cgltf_attribute_type_texcoord, 0);
      auto* tangent = cgltf_find_accessor(&prim, cgltf_attribute_type_tangent, 0);
      auto issue = out.uv.check(out.inputs());
      if (issue == rd::forward_layout_issue::unsupported_normal_uv)
        throw std::runtime_error("normalTexture 只支持 UV0 正缩放和平移");
      if (issue != rd::forward_layout_issue::none)
        throw std::runtime_error("无效的 KHR_texture_transform");
      auto* second = cgltf_find_accessor(&prim, cgltf_attribute_type_texcoord, 1);
      if (out.textures && (!uv || uv->type != cgltf_type_vec2 || uv->count != pos->count))
        throw std::runtime_error("缺少或无效的 TEXCOORD_0");
      for (const auto& slot : out.uv.slots())
        if (slot.set == rd::surface_uv_set::uv1) {
          if (!second || second->type != cgltf_type_vec2 || second->count != pos->count)
            throw std::runtime_error("缺少或无效的 TEXCOORD_1");
          out.uv1.resize(pos->count);
          break;
        }
      if (out.textures.normal &&
          (!tangent || tangent->type != cgltf_type_vec4 || tangent->count != pos->count))
        throw std::runtime_error("normalTexture 需要有效的 TANGENT");
      out.vertices.resize(pos->count);
      for (size_t i = 0; i < pos->count; i++) {
        auto& v = out.vertices[i];
        if (out.textures)
          require(cgltf_accessor_read_float(uv, i, v.uv, 2) && std::isfinite(v.uv[0]) &&
                  std::isfinite(v.uv[1]));
        if (!out.uv1.empty()) {
          auto& value = out.uv1[i];
          require(cgltf_accessor_read_float(second, i, value.data(), 2) &&
                  std::isfinite(value[0]) && std::isfinite(value[1]));
        }
        if (out.textures.normal) {
          require(cgltf_accessor_read_float(tangent, i, v.tangent, 4) &&
                  std::abs(v.tangent[3]) == 1);
          for (float x : v.tangent)
            require(std::isfinite(x));
        }
        require(cgltf_accessor_read_float(pos, i, v.position, 3) &&
                cgltf_accessor_read_float(normal, i, v.normal, 3));
        for (unsigned j = 0; j < 3; ++j) {
          float x = m[j] * v.position[0] + m[j + 4] * v.position[1] + m[j + 8] * v.position[2] +
                    m[j + 12];
          require(std::isfinite(x) && std::isfinite(v.normal[j]));
          low[j] = std::min(low[j], x);
          high[j] = std::max(high[j], x);
        }
      }
      auto count = prim.indices ? prim.indices->count : pos->count;
      require(count && count % 3 == 0 && count <= UINT32_MAX &&
              (!prim.indices || !prim.indices->is_sparse));
      out.indices.reserve(count);
      for (size_t i = 0; i < count; ++i) {
        auto index = prim.indices ? cgltf_accessor_read_index(prim.indices, i) : i;
        require(index < pos->count);
        out.indices.push_back(static_cast<std::uint32_t>(index));
      }
    }
  }
  // 对整个场景做统一平移和缩放，保留节点相对位置和法线变换。
  float extent = 0;
  for (unsigned j = 0; j < 3; ++j)
    extent = std::max(extent, high[j] - low[j]);
  require(extent > 0 && std::isfinite(extent));
  for (auto& p : parts) {
    for (unsigned j = 0; j < 3; ++j) {
      p.world[12 + j] -= (high[j] + low[j]) * .5f;
      for (unsigned c = 0; c < 4; c++)
        p.world[4 * c + j] *= 1.6f / extent;
    }
  }
  return parts;
}

caors::vector<caors::vec3> sky(unsigned n) {
  caors::vector<caors::vec3> pixels(6 * n * n);
  // 按世界方向的高度生成天空，让六个面的亮度连续过渡。
  for (unsigned face = 0; face < 6; ++face)
    for (unsigned y = 0; y < n; ++y)
      for (unsigned x = 0; x < n; ++x) {
        float u = (2.f * x + 1) / n - 1, v = (2.f * y + 1) / n - 1;
        float h = (face == 2 ? 1.f : face == 3 ? -1.f : -v) / std::sqrt(1 + u * u + v * v);
        float w = std::pow(.5f + .5f * h, 5.f);
        pixels[(face * n + y) * n + x] =
            caors::vec3{.24f, .32f, .46f} + caors::vec3{.76f, .62f, .34f} * w;
      }
  return pixels;
}
} // namespace
} // namespace viewer

namespace viewer_decoder {
namespace {
using namespace viewer;
using transfer::check;
using input = std::span<const std::byte>;
using output = std::span<std::byte>;
auto parse(input bytes) {
  cgltf_options options{};
  cgltf_data* raw = nullptr;
  require(!bytes.empty() &&
          cgltf_parse(&options, bytes.data(), bytes.size(), &raw) == cgltf_result_success);
  return std::unique_ptr<cgltf_data, decltype(&cgltf_free)>(raw, cgltf_free);
}
// 首字节区分正常结果和业务诊断，保留模型属性名等定位信息。
template <class Fn> computed run(output bytes, Fn fn) noexcept {
  if (bytes.empty())
    return caors::unexpected<std::uint32_t>{invalid_request};
  try {
    transfer::writer out{bytes};
    out.value(std::uint8_t{0});
    fn(out);
    return bytes.size() - out.rest.size();
  } catch (const std::exception& error) {
    auto size = std::min(bytes.size() - 1, std::strlen(error.what()));
    bytes[0] = std::byte{1};
    std::memcpy(bytes.data() + 1, error.what(), size);
    return size + 1;
  } catch (...) {
    return caors::unexpected<std::uint32_t>{allocation_failed};
  }
}
}
computed environment(input data, output bytes) noexcept {
  return run(bytes, [&](auto& out) {
    constexpr unsigned edge = 32;
    auto faces =
        data.size() == 1 && data.front() == std::byte{} ? sky(edge) : load_environment(data, edge);
    auto asset = rd::environment_asset::bake(edge, faces, 128);
    if (!asset)
      throw std::runtime_error("环境烘焙失败");
    out.put(asset->bytes());
  });
}
computed dependencies(input data, output bytes) noexcept {
  return run(bytes, [&](auto& out) {
    auto doc = parse(data);
    // 按节点实例和访问器计数预估接收区，避免为小模型保留最大输出。
    std::uint64_t capacity = 4096;
    auto add = [&](std::size_t count, std::size_t stride) {
      check(count <= (mesh.max_output - capacity) / stride);
      capacity += count * stride;
    };
    for (size_t i = 0; i < doc->nodes_count; ++i) {
      auto* geometry = doc->nodes[i].mesh;
      if (!geometry)
        continue;
      for (size_t j = 0; j < geometry->primitives_count; ++j) {
        auto& primitive = geometry->primitives[j];
        auto* pos = cgltf_find_accessor(&primitive, cgltf_attribute_type_position, 0);
        if (!pos)
          continue;
        add(1, 1024);
        add(pos->count, sizeof(vertex) + sizeof(std::array<float, 2>));
        add(primitive.indices ? primitive.indices->count : pos->count, sizeof(std::uint32_t));
      }
    }
    for (size_t i = 0; i < doc->images_count; ++i) {
      auto& img = doc->images[i];
      if (img.buffer_view)
        add(img.buffer_view->size, 1);
      if (img.uri)
        add(std::strlen(img.uri), 1);
    }
    out.value(static_cast<std::uint32_t>(capacity));
    for (size_t i = 0; i < doc->buffers_count; ++i) {
      auto& b = doc->buffers[i];
      if (!b.uri || std::string_view(b.uri).starts_with("data:"))
        continue;
      require(b.size && b.size <= file_limit);
      auto name = relative_file(b.uri);
      out.sequence(name);
      out.value(static_cast<std::uint32_t>(b.size));
    }
  });
}
computed geometry(input data, output bytes) noexcept {
  return run(bytes, [&](auto& out) {
    transfer::reader in{data};
    auto doc = parse(in.take(in.count()));
    for (size_t i = 0; i < doc->buffers_count; ++i) {
      auto& b = doc->buffers[i];
      if (!b.uri || std::string_view(b.uri).starts_with("data:"))
        continue;
      in.take((4 - (data.size() - in.rest.size()) % 4) % 4);
      // cgltf 的字段是 void*，校验与提取只读，生命周期限定在本次计算内。
      b.data = const_cast<std::byte*>(in.take(b.size).data());
      b.data_free_method = cgltf_data_free_method_none;
    }
    cgltf_options options{};
    require(cgltf_load_buffers(&options, doc.get(), nullptr) == cgltf_result_success);
    auto parts = extract(doc.get());
    out.value(static_cast<std::uint32_t>(parts.size()));
    for (auto& p : parts) {
      out.sequence(p.vertices);
      out.sequence(p.indices);
      out.sequence(p.uv1);
      transfer::fields(out, p);
    }
  });
}
} // namespace viewer_decoder
