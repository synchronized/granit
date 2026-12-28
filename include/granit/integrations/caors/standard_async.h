// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once
#include <granit/integrations/caors/rendering_async.h>
#include <granit/standard/environment/environment.h>
#include <granit/standard/forward/forward.h>
#include <granit/standard/material/surface.h>
#include <granit/standard/post/post.h>

namespace granit::rendering {
/** 在设备执行器上创建共享中性输入。设备须活过等待，取消不撤回已接纳的上传。 */
inline caors::task<gpu::await_result<surface_default_resources, material_issue>>
create_surface_defaults(const gpu::device& device) {
  using result = gpu::await_result<surface_default_resources, material_issue>;
  auto failure = [](auto error) { return caors::unexpected{result::error_type{error}}; };
  auto issue = [&](auto error, material_issue fallback) {
    if (auto* e = std::get_if<caors::submit_error>(&error))
      return failure(*e);
    if (auto* e = std::get_if<caors::operation_failure>(&error))
      return failure(*e);
    return failure(fallback);
  };
  surface_default_resources resources;
  constexpr auto usage = gpu::texture_usage::sampled | gpu::texture_usage::copy_dst;
  // 半精度精确表示 0.5，避免 8 位 UNORM 解码后产生微小法线偏移。
  for (bool normal : {false, true}) {
    auto texture =
        co_await device.request_texture({1, 1, 1, 1, gpu::texture_format::rgba16_float, usage});
    if (!texture)
      co_return issue(texture.error(), material_issue::allocation_failed);
    auto view = co_await device.request_texture_view(texture->ref());
    if (!view)
      co_return issue(view.error(), material_issue::allocation_failed);
    (normal ? resources.flat_normal : resources.white) = std::move(*texture);
    (normal ? resources.normal_view : resources.white_view) = std::move(*view);
  }
  constexpr auto linear = gpu::filter_mode::linear;
  constexpr auto repeat = gpu::address_mode::repeat;
  auto sampler = co_await device.request_sampler({linear, linear, linear, repeat, repeat});
  if (!sampler)
    co_return issue(sampler.error(), material_issue::allocation_failed);
  resources.sampler = std::move(*sampler);
  auto batch = device.create_upload_batch();
  constexpr std::uint16_t one = 0x3c00, half = 0x3800;
  constexpr std::uint16_t white[]{one, one, one, one}, flat[]{half, half, one, one};
  constexpr gpu::texture_region pixel{0, 0, 0, 0, 1, 1};
  if (!batch ||
      !batch->upload_texture(resources.white.ref(), pixel, {}, std::as_bytes(std::span(white))) ||
      !batch->upload_texture(resources.flat_normal.ref(), pixel, {},
                             std::as_bytes(std::span(flat))))
    co_return failure(material_issue::upload_failed);
  auto commands = std::move(*batch).finish();
  if (!commands)
    co_return failure(material_issue::upload_failed);
  auto sent = co_await gpu::submit_request{device.default_queue(), std::move(*commands)};
  if (!sent)
    co_return issue(sent.error(), material_issue::upload_failed);
  if (!sent->accepted() || !sent->observer)
    co_return failure(material_issue::upload_failed);
  auto done = co_await std::move(*sent->observer);
  if (!done)
    co_return issue(done.error(), material_issue::upload_failed);
  co_return result{std::move(resources)};
}

/** 在设备执行器上移交请求，宿主仍须推进原实例。取消不会撤回已接纳的工作。 */
inline auto caors_as_task(caors::scope& owner, environment_request request) {
  return gpu::detail::compound_async::run<environment_map, environment_issue>(owner,
                                                                              std::move(request));
}
/** 在设备执行器上移交请求，宿主仍须推进原实例。取消不会撤回已接纳的工作。 */
inline auto caors_as_task(caors::scope& owner, post_request request) {
  return gpu::detail::compound_async::run<post_filter, material_issue>(owner, std::move(request));
}
/** 等待天空或不透明绘制准备就绪。 */
inline auto caors_as_task(caors::scope& owner, opaque_request request) {
  return gpu::detail::compound_async::run<forward_opaque, material_issue>(owner,
                                                                          std::move(request));
}
/** 仅等待本次准备，视图继续持有阴影缓存。 */
inline auto caors_as_task(caors::scope& owner, forward_view_state::request request) {
  return gpu::detail::compound_async::run<forward_recipe, material_issue>(owner,
                                                                          std::move(request));
}
} // namespace granit::rendering
