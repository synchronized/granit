// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include "command/recording.h"
#include "pipeline.h"

namespace granit::gpu::detail {

profile_capabilities timestamp_caps(native_task& task) noexcept {
  bool ok = wgpuDeviceHasFeature(task.device, WGPUFeatureName_TimestampQuery);
  return {true, ok, ok, false, false};
}
namespace {
struct web_page final : native_resource {
  WGPUBuffer handle{};
  std::unique_ptr<std::byte[]> data;
  ~web_page() override {
    if (handle)
      wgpuBufferRelease(handle);
  }
};
struct command_execution final : recorded_work {
  ~command_execution() override { retire(); }

  WGPUCommandBuffer commands{};
  WGPUCommandEncoder encoder{};
  WGPUBuffer download_buffer{};
  bool mapping{}, mapped{};
  WGPURenderPassEncoder render{};
  WGPUComputePassEncoder compute{};
  WGPUDevice device{};
  progress_channel* channel{};
  unsigned callbacks{};
  bool failed{};
  bool quiet() const noexcept override { return callbacks == 0; }
  template <class F> void checked(F action) noexcept {
    wgpuDevicePushErrorScope(device, WGPUErrorFilter_Validation);
    action();
    auto cb = WGPU_POP_ERROR_SCOPE_CALLBACK_INFO_INIT;
    arm_callback(cb, channel);
    cb.userdata1 = this;
    cb.callback = [](WGPUPopErrorScopeStatus status, WGPUErrorType type, WGPUStringView, void* data,
                     void* context) {
      auto& self = *static_cast<command_execution*>(data);
      self.failed |= status != WGPUPopErrorScopeStatus_Success || type != WGPUErrorType_NoError;
      --self.callbacks;
      signal_callback(context);
    };
    ++callbacks;
    if (!wgpuDevicePopErrorScope(device, cb).id) {
      signal_callback(cb.userdata2);
      --callbacks;
      failed = true;
    }
  }
  bool stage(command_use&, const std::byte*) noexcept override;
  bool pass(pass_action, const command_use*, std::uint32_t, std::uint32_t,
            std::uint32_t) noexcept override;
  void encode(const command_use&, std::uint64_t) noexcept override;
#if GRANIT_ENABLE_GPU_DEBUG_LABELS
  std::array<char, 256> command_name{};
  void name(std::string_view label, bool buffer) noexcept override {
    if (buffer)
      std::copy(label.begin(), label.end(), command_name.begin());
    else
      wgpuCommandEncoderSetLabel(encoder, {label.data(), label.size()});
  }
  void group(std::string_view label, bool entering) noexcept override {
    WGPUStringView text{label.data(), label.size()};
    if (render) {
      if (entering)
        wgpuRenderPassEncoderPushDebugGroup(render, text);
      else
        wgpuRenderPassEncoderPopDebugGroup(render);
    } else if (compute) {
      if (entering)
        wgpuComputePassEncoderPushDebugGroup(compute, text);
      else
        wgpuComputePassEncoderPopDebugGroup(compute);
    } else if (entering)
      wgpuCommandEncoderPushDebugGroup(encoder, text);
    else
      wgpuCommandEncoderPopDebugGroup(encoder);
  }
#endif
  void marker(std::string_view label) noexcept override {
    if (!GRANIT_ENABLE_GPU_DEBUG_LABELS)
      return;
    WGPUStringView text{label.data(), label.size()};
    if (render)
      wgpuRenderPassEncoderInsertDebugMarker(render, text);
    else if (compute)
      wgpuComputePassEncoderInsertDebugMarker(compute, text);
    else
      wgpuCommandEncoderInsertDebugMarker(encoder, text);
  }
#if GRANIT_ENABLE_GPU_PROFILING
  WGPUQuerySet queries{};
  WGPUBuffer resolved{}, read_times{};
  bool reading{}, read_done{};
  bool timestamps(profile_kind kind) noexcept override {
    return (kind == profile_kind::render || kind == profile_kind::compute) &&
           wgpuDeviceHasFeature(device, WGPUFeatureName_TimestampQuery);
  }
  void stamp(unsigned, bool starting) noexcept override {
    if (!starting || queries)
      return;
    auto query = WGPU_QUERY_SET_DESCRIPTOR_INIT;
    query.type = WGPUQueryType_Timestamp;
    query.count = 2 * profile_state::per_block;
    queries = wgpuDeviceCreateQuerySet(device, &query);
  }
  void resolve_times() noexcept {
    if (!queries)
      return;
    auto buffer = WGPU_BUFFER_DESCRIPTOR_INIT;
    buffer.size = samples.used * 16;
    buffer.usage = WGPUBufferUsage_QueryResolve | WGPUBufferUsage_CopySrc;
    resolved = wgpuDeviceCreateBuffer(device, &buffer);
    if (!resolved)
      return;
    buffer.usage = WGPUBufferUsage_CopyDst | WGPUBufferUsage_MapRead;
    read_times = wgpuDeviceCreateBuffer(device, &buffer);
    if (!read_times)
      return;
    wgpuCommandEncoderResolveQuerySet(encoder, queries, 0, samples.used * 2, resolved, 0);
    wgpuCommandEncoderCopyBufferToBuffer(encoder, resolved, 0, read_times, 0, buffer.size);
  }
  void map_times() noexcept {
    reading = true;
    auto cb = WGPU_BUFFER_MAP_CALLBACK_INFO_INIT;
    cb.mode = WGPUCallbackMode_AllowProcessEvents;
    cb.userdata1 = this;
    cb.callback = [](WGPUMapAsyncStatus status, WGPUStringView, void* data, void*) {
      auto& work = *static_cast<command_execution*>(data);
      auto& batch_times = work.samples;
      if (status == WGPUMapAsyncStatus_Success) {
        auto* raw = static_cast<const std::uint64_t*>(
            wgpuBufferGetConstMappedRange(work.read_times, 0, batch_times.used * 16));
        if (raw)
          for (unsigned i = 0; i < batch_times.used; ++i)
            batch_times.data[i].duration =
                elapsed_ticks({&batch_times, raw[2 * i]}, {&batch_times, raw[2 * i + 1]}, 64, 1,
                              std::chrono::nanoseconds::max());
        wgpuBufferUnmap(work.read_times);
      }
      work.read_done = true;
    };
    if (!wgpuBufferMapAsync(read_times, WGPUMapMode_Read, 0, samples.used * 16, cb).id)
      read_done = true;
  }
#endif
  bool finish() noexcept override {
    if (!encoder || failed)
      return false;
    checked([&] {
#if GRANIT_ENABLE_GPU_PROFILING
      resolve_times();
#endif
      auto info = WGPU_COMMAND_BUFFER_DESCRIPTOR_INIT;
#if GRANIT_ENABLE_GPU_DEBUG_LABELS
      if (command_name[0])
        info.label = {command_name.data(), WGPU_STRLEN};
#endif
      commands = wgpuCommandEncoderFinish(encoder, &info);
    });
    wgpuCommandEncoderRelease(std::exchange(encoder, nullptr));
    return commands && !failed;
  }
  evidence result{};
  submission_evidence start(native_task& task) noexcept override {
    channel = task.channel.get();
    if (!commands) {
      device = task.device;
      encoder = wgpuDeviceCreateCommandEncoder(device, nullptr);
      if (!encoder)
        return submission_evidence::rejected_consumed;
      commands = wgpuCommandEncoderFinish(encoder, nullptr);
      wgpuCommandEncoderRelease(std::exchange(encoder, nullptr));
      if (!commands)
        return submission_evidence::rejected_consumed;
    }
    auto callback = WGPU_QUEUE_WORK_DONE_CALLBACK_INFO_INIT;
    callback.userdata1 = this;
    callback.callback = [](WGPUQueueWorkDoneStatus status, WGPUStringView, void* data,
                           void* context) {
      auto& self = *static_cast<command_execution*>(data);
      if (status == WGPUQueueWorkDoneStatus_Success)
        self.result = {caors::errc::success, true};
      else
        self.result = {caors::errc::backend_failure, false};
      signal_callback(context);
    };
    checked([&] {
      // 私有页只在统一提交时写入队列，录制或拒绝不产生队列工作。
      for (auto& use : uses) {
        if (!use.slice)
          continue;
        auto& page = static_cast<web_page&>(*use.slice->page->buffer);
        wgpuQueueWriteBuffer(task.queue, page.handle, use.slice->offset,
                             page.data.get() + use.slice->offset,
                             static_cast<std::size_t>(use.size));
      }
      wgpuQueueSubmit(task.queue, 1, &commands);
    });
    arm_callback(callback, channel);
    if (!wgpuQueueOnSubmittedWorkDone(task.queue, callback).id) {
      signal_callback(callback.userdata2);
      return submission_evidence::indeterminate;
    }
    return submission_evidence::accepted;
  }
  evidence inspect() noexcept override {
    if (!quiet())
      return {{}, false, false, false};
#if GRANIT_ENABLE_GPU_PROFILING
    if (read_times && !reading && !failed && result.safe && result.outcome == caors::errc::success)
      map_times();
    if (reading && !read_done)
      return {caors::errc::success, false, false, false};
#endif
    // 尚未发起映射时可省略交付。映射一旦开始，放弃观察也必须等待回调解除借用。
    if (download_buffer && (mapping || !output->abandoned) && !failed && result.safe &&
        result.outcome == caors::errc::success) {
      if (!mapping) {
        mapping = true;
        auto cb = WGPU_BUFFER_MAP_CALLBACK_INFO_INIT;
        cb.mode = WGPUCallbackMode_AllowProcessEvents;
        cb.userdata1 = this;
        cb.callback = [](WGPUMapAsyncStatus status, WGPUStringView, void* data, void*) {
          auto& work = *static_cast<command_execution*>(data);
          if (status == WGPUMapAsyncStatus_Success) {
            work.output->copy(
                wgpuBufferGetConstMappedRange(work.download_buffer, 0, work.output->size));
            wgpuBufferUnmap(work.download_buffer);
          }
          work.mapped = true;
        };
        if (!wgpuBufferMapAsync(download_buffer, WGPUMapMode_Read, 0, output->size, cb).id)
          mapped = true;
      }
      // 队列可以先完成，映射回调仍借用命令和暂存缓冲区。
      if (!mapped)
        return {caors::errc::success, false, false, false};
    }
    auto current = result;
    if (failed)
      current.outcome = caors::errc::backend_failure;
    return current;
  }
  void retire() noexcept override {
#if GRANIT_ENABLE_GPU_PROFILING
    if (queries)
      wgpuQuerySetRelease(std::exchange(queries, nullptr));
    if (resolved)
      wgpuBufferRelease(std::exchange(resolved, nullptr));
    if (read_times)
      wgpuBufferRelease(std::exchange(read_times, nullptr));
#endif
    if (render)
      wgpuRenderPassEncoderRelease(std::exchange(render, nullptr));
    if (compute)
      wgpuComputePassEncoderRelease(std::exchange(compute, nullptr));
    if (encoder)
      wgpuCommandEncoderRelease(std::exchange(encoder, nullptr));
    // 异步验证失败后隔离相关页，已借出的切片仍独立保活至安全结束。
    if (failed)
      for (auto& use : uses)
        if (use.slice)
          use.slice->page->dedicated = true;
    uses.clear();
    if (commands)
      wgpuCommandBufferRelease(std::exchange(commands, nullptr));
  }
};
}
batch make_probe() noexcept {
  return std::unique_ptr<execution>(new (std::nothrow) command_execution);
}
bool command_execution::stage(command_use& use, const std::byte* input) noexcept {
  if (input) {
    stage_error = memory->upload(
        use.slice, use.size, use.kind == access_kind::upload_texture ? 16u : 4u,
        [&](std::uint64_t capacity, memory_account& account) -> native_resource* {
          auto page = std::unique_ptr<web_page>(new (std::nothrow) web_page);
          if (!page || capacity > SIZE_MAX || !page->charge.reserve(account, capacity * 2, 0))
            return nullptr;
          page->data.reset(new (std::nothrow) std::byte[static_cast<std::size_t>(capacity)]);
          if (!page->data)
            return nullptr;
          auto info = WGPU_BUFFER_DESCRIPTOR_INIT;
          info.size = capacity;
          info.usage = WGPUBufferUsage_CopySrc | WGPUBufferUsage_CopyDst;
          checked([&] { page->handle = wgpuDeviceCreateBuffer(device, &info); });
          if (!page->handle)
            page->code = caors::errc::backend_failure;
          return page.release();
        },
        [&](const upload_slice& slice) {
          auto& page = static_cast<web_page&>(*slice.page->buffer);
          use.copy_input(page.data.get() + slice.offset, input);
          if (use.kind == access_kind::upload_texture) {
            auto src = WGPU_TEXEL_COPY_BUFFER_INFO_INIT;
            src.buffer = page.handle;
            src.layout.offset = slice.offset;
            src.layout.bytesPerRow = static_cast<std::uint32_t>(use.pitch);
            auto info = format_info(use.target->image.format);
            src.layout.rowsPerImage = static_cast<std::uint32_t>(use.size / use.pitch);
            auto dst = WGPU_TEXEL_COPY_TEXTURE_INFO_INIT;
            dst.texture = static_cast<image_allocation&>(*use.target->native).handle;
            dst.mipLevel = use.region.mip;
            dst.origin = {use.region.x, use.region.y, use.region.layer};
            // 小 mip 和边缘区域的物理复制范围须补到整块。
            WGPUExtent3D extent{(1 + (use.region.width - 1) / info.block_width) * info.block_width,
                                src.layout.rowsPerImage * info.block_height, 1};
            checked([&] { wgpuCommandEncoderCopyBufferToTexture(encoder, &src, &dst, &extent); });
            return !failed;
          }
          auto target = static_cast<allocation&>(*use.target->native).handle;
          checked([&] {
            wgpuCommandEncoderCopyBufferToBuffer(encoder, page.handle, slice.offset, target,
                                                 use.offset, use.size);
          });
          return !failed;
        },
        2, &rejection); // CPU 副本和队列复制源各计一次。
    return stage_error == caors::errc::success;
  }
  auto* buffer = new (std::nothrow) allocation;
  if (!buffer)
    return false;
  use.staging.reset(buffer);
  if (!buffer->charge.reserve(memory->readback, use.size, use.size)) {
    stage_error = caors::errc::out_of_memory;
    return false;
  }
  checked([&] {
    auto info = WGPU_BUFFER_DESCRIPTOR_INIT;
    info.size = use.size;
    info.usage = WGPUBufferUsage_CopyDst | WGPUBufferUsage_MapRead;
    buffer->handle = wgpuDeviceCreateBuffer(device, &info);
    if (!buffer->handle) {
      failed = true;
      return;
    }
    download_buffer = buffer->handle;
    if (use.kind == access_kind::read_texture) {
      auto src = WGPU_TEXEL_COPY_TEXTURE_INFO_INIT;
      src.texture = static_cast<image_allocation&>(*use.target->parent->native).handle;
      src.mipLevel = use.target->view.base_mip;
      src.origin.z = use.target->view.base_layer;
      auto dst = WGPU_TEXEL_COPY_BUFFER_INFO_INIT;
      dst.buffer = buffer->handle;
      dst.layout.bytesPerRow = static_cast<std::uint32_t>(output->pitch);
      auto info = format_info(use.target->image.format);
      dst.layout.rowsPerImage = static_cast<std::uint32_t>(output->block_rows);
      WGPUExtent3D extent{(1 + (output->data.width - 1) / info.block_width) * info.block_width,
                          dst.layout.rowsPerImage * info.block_height, 1};
      wgpuCommandEncoderCopyTextureToBuffer(encoder, &src, &dst, &extent);
    } else {
      auto handle = static_cast<allocation&>(*use.target->native).handle;
      wgpuCommandEncoderCopyBufferToBuffer(encoder, handle, use.offset, buffer->handle, 0,
                                           use.size);
    }
  });
  return !failed;
}
bool command_execution::pass(pass_action action, const command_use* use, std::uint32_t x,
                             std::uint32_t y, std::uint32_t z) noexcept {
  if (failed)
    return false;
  checked([&] {
#if GRANIT_ENABLE_GPU_PROFILING
    auto writes = WGPU_PASS_TIMESTAMP_WRITES_INIT;
    if (samples.pass && queries) {
      writes.querySet = queries;
      writes.beginningOfPassWriteIndex = 2 * (samples.pass - 1);
      writes.endOfPassWriteIndex = writes.beginningOfPassWriteIndex + 1;
    }
#endif
    switch (action) {
    case pass_action::clear:
    case pass_action::load: {
      auto color = WGPU_RENDER_PASS_COLOR_ATTACHMENT_INIT;
      color.view = static_cast<view_allocation&>(*use->target->native).handle;
      color.loadOp = action == pass_action::clear ? WGPULoadOp_Clear : WGPULoadOp_Load;
      color.storeOp = WGPUStoreOp_Store;
      color.clearValue = {0, 0, 0, 0};
      auto info = WGPU_RENDER_PASS_DESCRIPTOR_INIT;
#if GRANIT_ENABLE_GPU_PROFILING
      if (writes.querySet)
        info.timestampWrites = &writes;
#endif
      bool depth_only = use->target->image.format == texture_format::depth32_float;
      if (!depth_only) {
        info.colorAttachmentCount = 1;
        info.colorAttachments = &color;
      }
      auto depth = WGPU_RENDER_PASS_DEPTH_STENCIL_ATTACHMENT_INIT;
      if (depth_only || use->depth) {
        auto& view = depth_only ? use->target : use->depth;
        depth.view = static_cast<view_allocation&>(*view->native).handle;
        depth.depthLoadOp =
            use->depth_load == attachment_load::clear ? WGPULoadOp_Clear : WGPULoadOp_Load;
        depth.depthClearValue = use->depth_clear;
        depth.depthStoreOp = WGPUStoreOp_Store;
        info.depthStencilAttachment = &depth;
      }
      render = wgpuCommandEncoderBeginRenderPass(encoder, &info);
      failed |= !render;
      break;
    }
    case pass_action::compute: {
      auto info = WGPU_COMPUTE_PASS_DESCRIPTOR_INIT;
#if GRANIT_ENABLE_GPU_PROFILING
      if (writes.querySet)
        info.timestampWrites = &writes;
#endif
      compute = wgpuCommandEncoderBeginComputePass(encoder, &info);
      failed |= !compute;
      break;
    }
    case pass_action::draw: {
      using pipeline = binding_allocation<WGPURenderPipeline, wgpuRenderPipelineRelease>;
      auto clip = use->clip;
      wgpuRenderPassEncoderSetScissorRect(render, clip.x, clip.y, clip.width, clip.height);
      wgpuRenderPassEncoderSetPipeline(render, static_cast<pipeline&>(*use->target->native).handle);
      std::uint32_t index = 0;
      std::span<const std::uint32_t> offsets = use->offsets;
      for (auto& input : render_inputs()) {
        auto count = input->bindings->dynamic.size();
        wgpuRenderPassEncoderSetBindGroup(render, index++,
                                          static_cast<group_object&>(*input->native).handle, count,
                                          count ? offsets.data() : nullptr);
        offsets = offsets.subspan(count);
      }
      for (std::uint32_t i = 0; i < use->streams.size(); ++i) {
        auto& s = use->streams[i];
        wgpuRenderPassEncoderSetVertexBuffer(render, i,
                                             static_cast<allocation&>(*s.buffer->native).handle,
                                             s.offset, s.begin - s.offset + s.size);
      }
      auto& idx = use->indices;
      if (idx.buffer) {
        wgpuRenderPassEncoderSetIndexBuffer(
            render, static_cast<allocation&>(*idx.buffer->native).handle,
            use->index_type == index_format::uint16 ? WGPUIndexFormat_Uint16
                                                    : WGPUIndexFormat_Uint32,
            idx.offset, idx.begin - idx.offset + idx.size);
        wgpuRenderPassEncoderDrawIndexed(render, x, y, z, 0, 0);
      } else
        wgpuRenderPassEncoderDraw(render, x, y, use->streams.empty() ? 0 : z, 0);
      break;
    }
    case pass_action::dispatch: {
      using pipeline = binding_allocation<WGPUComputePipeline, wgpuComputePipelineRelease>;
      wgpuComputePassEncoderSetPipeline(compute,
                                        static_cast<pipeline&>(*use->target->native).handle);
      if (use->source)
        wgpuComputePassEncoderSetBindGroup(
            compute, 0, static_cast<group_object&>(*use->source->native).handle,
            static_cast<std::uint32_t>(use->offsets.size()), use->offsets.data());
      wgpuComputePassEncoderDispatchWorkgroups(compute, x, y, z);
      break;
    }
    case pass_action::end:
      if (render) {
        wgpuRenderPassEncoderEnd(render);
        wgpuRenderPassEncoderRelease(std::exchange(render, nullptr));
      } else {
        wgpuComputePassEncoderEnd(compute);
        wgpuComputePassEncoderRelease(std::exchange(compute, nullptr));
      }
      break;
    }
  });
  return !failed;
}

void command_execution::encode(const command_use& use, std::uint64_t start) noexcept {
  auto handle = [](const retained& r) { return static_cast<allocation&>(*r->native).handle; };
  checked([&] {
    if (use.source)
      wgpuCommandEncoderCopyBufferToBuffer(encoder, handle(use.source), start, handle(use.target),
                                           use.offset, use.size);
    else
      wgpuCommandEncoderClearBuffer(encoder, handle(use.target), use.offset, use.size);
  });
}
std::unique_ptr<recorded_work> begin_commands(native_task& task) noexcept {
  std::unique_ptr<command_execution> work(new (std::nothrow) command_execution);
  if (!work)
    return {};
  work->device = task.device;
  work->channel = task.channel.get();
  work->rendering = true;
  auto limits = WGPU_LIMITS_INIT;
  if (wgpuDeviceGetLimits(task.device, &limits) != WGPUStatus_Success)
    return {};
  work->max_bind_groups = limits.maxBindGroups;
  for (auto& n : work->max_groups)
    n = limits.maxComputeWorkgroupsPerDimension;
  work->encoder = wgpuDeviceCreateCommandEncoder(task.device, nullptr);
  if (!work->encoder)
    return {};
  return work;
}

} // namespace granit::gpu::detail
