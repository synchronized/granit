// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include "resources.h"

namespace granit::gpu::detail {

native_resource* create_buffer(native_task& task, buffer_desc desc,
                               memory_account& account) noexcept {
  auto* out = new (std::nothrow) allocation;
  if (!out)
    return nullptr;
  if (desc.require_mapping) {
    out->code = caors::errc::unsupported;
    return out;
  }
  if (!out->reserve(account, desc.size, desc.size)) {
    out->code = caors::errc::out_of_memory;
    return out;
  }
  auto info = WGPU_BUFFER_DESCRIPTOR_INIT;
  info.size = desc.size;
  if ((desc.usage | buffer_usage::copy_src) == desc.usage)
    info.usage |= WGPUBufferUsage_CopySrc;
  if ((desc.usage | buffer_usage::copy_dst) == desc.usage)
    info.usage |= WGPUBufferUsage_CopyDst;
  if ((desc.usage | buffer_usage::uniform) == desc.usage)
    info.usage |= WGPUBufferUsage_Uniform;
  if ((desc.usage | buffer_usage::storage) == desc.usage)
    info.usage |= WGPUBufferUsage_Storage;
  if ((desc.usage | buffer_usage::vertex) == desc.usage)
    info.usage |= WGPUBufferUsage_Vertex;
  if ((desc.usage | buffer_usage::index) == desc.usage)
    info.usage |= WGPUBufferUsage_Index;
  return checked_create(task, out, [&] { return wgpuDeviceCreateBuffer(task.device, &info); });
}
texture_format_caps format_caps(native_task& task, texture_format format) noexcept {
  if (format_info(format).compressed) {
    auto family = compression_of(format);
    auto feature = family == compression_family::bc     ? WGPUFeatureName_TextureCompressionBC
                   : family == compression_family::astc ? WGPUFeatureName_TextureCompressionASTC
                                                        : WGPUFeatureName_TextureCompressionETC2;
    if (!wgpuDeviceHasFeature(task.device, feature))
      return {};
    return {texture_usage::sampled | texture_usage::copy_src | texture_usage::copy_dst, true, false,
            false, 0};
  }
  if (is_depth_format(format))
    return {texture_usage::render_attachment | texture_usage::sampled, false, true, false, 1};
  return {texture_usage::render_attachment | texture_usage::sampled | texture_usage::copy_src |
              texture_usage::copy_dst,
          true, false, true, 1};
}
caors::errc check_image(native_task& task, texture_desc image) noexcept {
  auto info = format_info(image.format);
  if (!info.bytes_per_block || image.width % info.block_width || image.height % info.block_height)
    return caors::errc::unsupported;
  const auto allowed = format_caps(task, image.format).usage;
  return (allowed | image.usage) == allowed ? caors::errc::success : caors::errc::unsupported;
}
native_resource* create_texture(native_task& task, texture_desc d,
                                memory_account& account) noexcept {
  auto* out = new (std::nothrow) image_allocation;
  if (!out)
    return nullptr;
  auto bytes = texture_bytes(d);
  if (!bytes || !out->reserve(account, bytes, bytes)) {
    out->code = caors::errc::out_of_memory;
    return out;
  }
  auto info = WGPU_TEXTURE_DESCRIPTOR_INIT;
  info.size = {d.width, d.height, d.layers};
  info.format = d.format == texture_format::depth32_float ? WGPUTextureFormat_Depth32Float
                                                          : color_format(d.format);
  info.mipLevelCount = d.mip_levels;
  info.dimension = WGPUTextureDimension_2D;
  auto used = [&](texture_usage u) { return (d.usage | u) == d.usage; };
  if (used(texture_usage::render_attachment))
    info.usage |= WGPUTextureUsage_RenderAttachment;
  if (used(texture_usage::sampled))
    info.usage |= WGPUTextureUsage_TextureBinding;
  if (used(texture_usage::copy_src))
    info.usage |= WGPUTextureUsage_CopySrc;
  if (used(texture_usage::copy_dst))
    info.usage |= WGPUTextureUsage_CopyDst;
  return checked_create(task, out, [&] { return wgpuDeviceCreateTexture(task.device, &info); });
}
native_resource* create_view(native_task& task, native_resource& image,
                             texture_view_desc d) noexcept {
  auto* out = new (std::nothrow) view_allocation;
  if (!out)
    return nullptr;
  auto info = WGPU_TEXTURE_VIEW_DESCRIPTOR_INIT;
  info.dimension = d.dimension == view_dimension::cube       ? WGPUTextureViewDimension_Cube
                   : d.dimension == view_dimension::d2_array ? WGPUTextureViewDimension_2DArray
                                                             : WGPUTextureViewDimension_2D;
  info.baseMipLevel = d.base_mip;
  info.mipLevelCount = d.mip_count;
  info.baseArrayLayer = d.base_layer;
  info.arrayLayerCount = d.layer_count;
  return checked_create(task, out, [&] {
    return wgpuTextureCreateView(static_cast<image_allocation&>(image).handle, &info);
  });
}
native_resource* create_sampler(native_task& task, sampler_desc d) noexcept {
  auto* out = new (std::nothrow) sampler_allocation;
  if (!out)
    return nullptr;
  auto info = WGPU_SAMPLER_DESCRIPTOR_INIT;
  constexpr WGPUAddressMode addresses[] = {WGPUAddressMode_ClampToEdge, WGPUAddressMode_Repeat,
                                           WGPUAddressMode_MirrorRepeat};
  info.addressModeU = addresses[static_cast<unsigned>(d.address_u)];
  info.addressModeV = addresses[static_cast<unsigned>(d.address_v)];
  info.addressModeW = addresses[static_cast<unsigned>(d.address_w)];
  constexpr WGPUCompareFunction comparisons[] = {
      WGPUCompareFunction_Undefined, WGPUCompareFunction_Never,        WGPUCompareFunction_Less,
      WGPUCompareFunction_Equal,     WGPUCompareFunction_LessEqual,    WGPUCompareFunction_Greater,
      WGPUCompareFunction_NotEqual,  WGPUCompareFunction_GreaterEqual, WGPUCompareFunction_Always};
  info.compare = comparisons[static_cast<unsigned>(d.compare)];
  info.minFilter =
      d.min_filter == filter_mode::linear ? WGPUFilterMode_Linear : WGPUFilterMode_Nearest;
  info.magFilter =
      d.mag_filter == filter_mode::linear ? WGPUFilterMode_Linear : WGPUFilterMode_Nearest;
  info.mipmapFilter = d.mip_filter == filter_mode::linear ? WGPUMipmapFilterMode_Linear
                                                          : WGPUMipmapFilterMode_Nearest;
  info.lodMinClamp = d.min_lod;
  info.lodMaxClamp = d.max_lod;
  return checked_create(task, out, [&] { return wgpuDeviceCreateSampler(task.device, &info); });
}

} // namespace granit::gpu::detail
