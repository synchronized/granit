// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include "resources.h"
#include <emscripten.h>

namespace granit::gpu::detail {

// 固定实际 Canvas，不能在异步请求时按同名选择器重新绑定。
// clang-format off
EM_JS(int, hold_canvas, (unsigned key, const char* text, unsigned length), {
  try {
    const canvas = document.querySelector(UTF8ToString(text, length));
    if (!(canvas instanceof HTMLCanvasElement) || !canvas.isConnected) return 0;
    const records = Module['granitCanvas'] || (Module['granitCanvas'] = new Map());
    if (Array.from(records.values()).includes(canvas)) return 0;
    records.set(key, canvas);
    return 1;
  } catch (_) { return 0; }
});
EM_JS(int, inspect_canvas, (unsigned key), {
  try {
    const canvas = Module['granitCanvas'].get(key);
    if (!canvas || !canvas.isConnected) return 0;
    if (!navigator.gpu || !canvas.getContext('webgpu')) return -1;
    return navigator.gpu.getPreferredCanvasFormat() === 'bgra8unorm' ? 2 : 1;
  } catch (_) { return -1; }
});
EM_JS(int, same_canvas, (unsigned key, const char* text), {
  try { return document.querySelector(UTF8ToString(text)) === Module['granitCanvas'].get(key); }
  catch (_) { return 0; }
});
EM_JS(void, begin_canvas_use, (unsigned key), {
  const active = Module['granitAcquired'] || (Module['granitAcquired'] = new Map());
  const lease = {};
  active.set(key,lease);
  queueMicrotask(() => {if (active.get(key) === lease) active.delete(key);});
});
EM_JS(int, current_canvas, (unsigned key), {
  const canvas = Module['granitCanvas'].get(key);
  return !!canvas && canvas.isConnected && Module['granitAcquired'].has(key);
});
EM_JS(void, drop_canvas, (unsigned key), {
  Module['granitCanvas'].delete(key);
});
// clang-format on
unsigned supported_sources() noexcept { return bit(surface_kind::canvas); }
caors::errc bind_target(surface_target& t) noexcept {
  if (t.source.kind() != surface_kind::canvas)
    return caors::errc::unsupported;
  auto text = t.selector();
  t.canvas_key = static_cast<unsigned>(reinterpret_cast<std::uintptr_t>(&t));
  if (text.empty() || text.find(char{}) != text.npos ||
      !hold_canvas(t.canvas_key, text.data(), text.size()))
    return caors::errc::invalid_argument;
  auto* selector = new (std::nothrow) char[text.size() + 1];
  if (!selector) {
    drop_canvas(t.canvas_key);
    return caors::errc::out_of_memory;
  }
  std::memcpy(selector, text.data(), text.size());
  selector[text.size()] = 0;
  t.source = surface_source::canvas({selector, text.size()});
  return caors::errc::success;
}
void unbind_target(surface_target& t) noexcept {
  delete[] t.selector().data();
  drop_canvas(t.canvas_key);
}
caors::result<surface_caps> inspect_target(native_task&, const surface_target& t) noexcept {
  auto format = inspect_canvas(t.canvas_key);
  if (format <= 0)
    return caors::unexpected{
        caors::error{format ? caors::errc::unsupported : caors::errc::invalid_argument}};
  return caps_builder::make(format == 1, format == 2, false, false);
}
namespace {
struct canvas_chain final : native_chain {
  WGPUSurface handle{};
  unsigned key{};
  bool current() const noexcept override { return current_canvas(key); }
  acquire_error acquire(resource_record& view) noexcept override {
    using caors::errc;
    if (inspect_canvas(key) <= 0)
      return {acquire_issue::surface_lost, errc::backend_failure};
    auto image = std::unique_ptr<image_allocation>(new (std::nothrow) image_allocation);
    auto target = std::unique_ptr<view_allocation>(new (std::nothrow) view_allocation);
    if (!image || !target)
      return {acquire_issue::failed, errc::out_of_memory};
    WGPUSurfaceTexture next{};
    wgpuSurfaceGetCurrentTexture(handle, &next);
    image->handle = next.texture;
    if (next.status == WGPUSurfaceGetCurrentTextureStatus_Timeout)
      return {acquire_issue::not_ready, errc::pending};
    if (!next.texture || (next.status != WGPUSurfaceGetCurrentTextureStatus_SuccessOptimal &&
                          next.status != WGPUSurfaceGetCurrentTextureStatus_SuccessSuboptimal))
      return {next.status == WGPUSurfaceGetCurrentTextureStatus_Lost ? acquire_issue::surface_lost
                                                                     : acquire_issue::outdated,
              errc::backend_failure};
    if (wgpuTextureGetWidth(next.texture) != actual.pixels.width ||
        wgpuTextureGetHeight(next.texture) != actual.pixels.height)
      return {acquire_issue::outdated, errc::backend_failure};
    target->handle = wgpuTextureCreateView(next.texture, nullptr);
    if (!target->handle)
      return {acquire_issue::failed, errc::backend_failure};
    view.native = std::move(target);
    view.parent->native = std::move(image);
    begin_canvas_use(key);
    return {};
  }
  present_receipt present() noexcept override {
    // 浏览器在事件结束后合成，无显式交换调用。
    return {present_disposition::consumed, target_state::ready, {}};
  }
  ~canvas_chain() override {
    if (handle) {
      wgpuSurfaceUnconfigure(handle);
      wgpuSurfaceRelease(handle);
    }
  }
};
}
bool presentation_busy(native_task&) noexcept { return false; }
native_chain* configure_target(native_task& task, const surface_target& t,
                               swapchain_desc desc) noexcept {
  auto* out = new (std::nothrow) canvas_chain;
  if (!out)
    return nullptr;
  out->key = t.canvas_key;
  out->actual = desc;
  auto caps = inspect_target(task, t);
  auto* selector = t.selector().data();
  if (!caps.ok() || !same_canvas(t.canvas_key, selector) || !supports(caps.value(), desc)) {
    out->code = caors::errc::unsupported;
    return out;
  }
  if (!desc.pixels.width || !desc.pixels.height)
    return out;
  auto limits = WGPU_LIMITS_INIT;
  if (wgpuDeviceGetLimits(task.device, &limits) != WGPUStatus_Success ||
      desc.pixels.width > limits.maxTextureDimension2D ||
      desc.pixels.height > limits.maxTextureDimension2D) {
    out->code = caors::errc::unsupported;
    return out;
  }
  WGPUEmscriptenSurfaceSourceCanvasHTMLSelector canvas{};
  canvas.chain.sType = WGPUSType_EmscriptenSurfaceSourceCanvasHTMLSelector;
  canvas.selector = {selector, t.selector().size()};
  auto source = WGPU_SURFACE_DESCRIPTOR_INIT;
  source.nextInChain = &canvas.chain;
  auto config = WGPU_SURFACE_CONFIGURATION_INIT;
  config.device = task.device;
  config.format = color_format(desc.color.format);
  config.usage = WGPUTextureUsage_RenderAttachment;
  config.width = desc.pixels.width;
  config.height = desc.pixels.height;
  config.presentMode = WGPUPresentMode_Fifo;
  config.alphaMode = WGPUCompositeAlphaMode_Auto;
  checked_create(task, out, [&] {
    auto handle = wgpuInstanceCreateSurface(task.instance, &source);
    if (handle)
      wgpuSurfaceConfigure(handle, &config);
    return handle;
  });
  return out;
}

} // namespace granit::gpu::detail
