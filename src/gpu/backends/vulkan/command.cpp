// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include "../../../shared/cpu_profile.h"
#include "command/recording.h"
#include "pipeline.h"
#include "swapchain.h"
#include <algorithm>

namespace granit::gpu::detail {

profile_capabilities timestamp_caps(native_task& task) noexcept {
  bool ok = task.selected->timestamp_bits && task.selected->timestamp_period > 0;
  return {true, ok, ok, ok, ok};
}
namespace {
struct command_execution final : recorded_work {
  ~command_execution() override { retire(); }

  native_task* owner{};
  VkFence fence{};
  VkDeviceMemory download_memory{};
  VkCommandPool pool{};
  VkCommandBuffer commands{};
  bool named{};
  bool stage(command_use&, const std::byte*) noexcept override;
  bool pass(pass_action, const command_use*, std::uint32_t, std::uint32_t,
            std::uint32_t) noexcept override;
  void transfer_barrier() noexcept;
  void render_barrier(bool entering) noexcept;
  VkImage presenting{};
  void encode(const command_use&, std::uint64_t) noexcept override;
  void name(std::string_view label, bool) noexcept override {
    char text[256]{};
    std::copy(label.begin(), label.end(), text);
    debug_object(*owner, commands, VK_OBJECT_TYPE_COMMAND_BUFFER, text);
    named = true;
  }
  void group(std::string_view label, bool entering) noexcept override {
    auto& api = owner->selected->functions;
    if (!api.vkCmdBeginDebugUtilsLabelEXT || !api.vkCmdEndDebugUtilsLabelEXT)
      return;
    if (!entering) {
      api.vkCmdEndDebugUtilsLabelEXT(commands);
      return;
    }
    char text[256]{};
    std::copy(label.begin(), label.end(), text);
    VkDebugUtilsLabelEXT tag{};
    tag.sType = VK_STRUCTURE_TYPE_DEBUG_UTILS_LABEL_EXT;
    tag.pLabelName = text;
    api.vkCmdBeginDebugUtilsLabelEXT(commands, &tag);
  }
#if GRANIT_ENABLE_GPU_PROFILING
  VkQueryPool queries{};
  std::chrono::steady_clock::time_point submitted_at{};
  bool timestamps(profile_kind) noexcept override {
    return owner->desc.request_timestamps && owner->selected->timestamp_bits &&
           (queries || active == pass_kind::outside);
  }
  void prepare_custom() noexcept override {
    if (!queries && samples.prepare_custom())
      create_queries();
  }
  void create_queries() noexcept {
    auto& api = owner->functions;
    VkQueryPoolCreateInfo info{};
    info.sType = VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO;
    info.queryType = VK_QUERY_TYPE_TIMESTAMP;
    info.queryCount = profile_state::per_block * 2;
    VkQueryPool created{};
    if (api.vkCreateQueryPool(owner->device, &info, nullptr, &created) != VK_SUCCESS)
      return;
    queries = created;
    api.vkCmdResetQueryPool(commands, queries, 0, info.queryCount);
  }
  void stamp(unsigned id, bool start_point) noexcept override {
    if (!queries && start_point && active == pass_kind::outside)
      create_queries();
    if (!queries)
      return;
    owner->functions.vkCmdWriteTimestamp(commands,
                                         start_point ? VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT
                                                     : VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT,
                                         queries, (id - 1) * 2 + (start_point ? 0 : 1));
  }
  void read_times() noexcept {
    GRANIT_PROFILE_DETAIL("gpu.vk.timestamps");
    if (!queries || samples.settled)
      return;
    std::uint64_t values[profile_state::per_block * 2]{};
    auto upper = std::chrono::duration_cast<std::chrono::nanoseconds>(
        std::chrono::steady_clock::now() - submitted_at);
    auto& gpu = *owner->selected;
    for (unsigned i = 0; i < samples.used; ++i) {
      auto* pair = values + 2 * i;
      if (owner->functions.vkGetQueryPoolResults(owner->device, queries, i * 2, 2,
                                                 2 * sizeof(*pair), pair, sizeof(*pair),
                                                 VK_QUERY_RESULT_64_BIT) == VK_SUCCESS)
        samples.data[i].duration = elapsed_ticks({&samples, pair[0]}, {&samples, pair[1]},
                                                 gpu.timestamp_bits, gpu.timestamp_period, upper);
    }
  }
#endif
  void marker(std::string_view label) noexcept override {
    auto insert = owner->selected->functions.vkCmdInsertDebugUtilsLabelEXT;
    if (!insert)
      return;
    char text[256];
    std::memcpy(text, label.data(), label.size());
    text[label.size()] = 0;
    VkDebugUtilsLabelEXT tag{};
    tag.sType = VK_STRUCTURE_TYPE_DEBUG_UTILS_LABEL_EXT;
    tag.pLabelName = text;
    insert(commands, &tag);
  }
  bool finish() noexcept override {
    for (const auto& use : uses) {
      if (!use.target || !use.target->native || use.target->native->direct != map_access::read)
        continue;
      VkMemoryBarrier host{};
      host.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
      host.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
      host.dstAccessMask = VK_ACCESS_HOST_READ_BIT;
      owner->functions.vkCmdPipelineBarrier(commands, VK_PIPELINE_STAGE_TRANSFER_BIT,
                                            VK_PIPELINE_STAGE_HOST_BIT, 0, 1, &host, 0, nullptr, 0,
                                            nullptr);
      break;
    }
    return owner->functions.vkEndCommandBuffer(commands) == VK_SUCCESS;
  }
  bool begin(native_task& task) noexcept {
    owner = &task;
    rendering = task.rendering;
    VkPhysicalDeviceProperties props{};
    task.selected->functions.vkGetPhysicalDeviceProperties(task.selected->physical, &props);
    max_bind_groups = props.limits.maxBoundDescriptorSets;
    std::copy_n(props.limits.maxComputeWorkGroupCount, 3, max_groups);
    auto& api = task.functions;
    VkFenceCreateInfo sync{};
    sync.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
    if (api.vkCreateFence(task.device, &sync, nullptr, &fence) != VK_SUCCESS)
      return false;
    if (task.idle_count) {
      auto slot = task.idle_commands[--task.idle_count];
      pool = slot.pool;
      commands = slot.commands;
    } else {
      GRANIT_PROFILE_DETAIL("gpu.vk.create_commands");
      VkCommandPoolCreateInfo desc{};
      desc.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
      desc.queueFamilyIndex = task.selected->family;
      if (api.vkCreateCommandPool(task.device, &desc, nullptr, &pool) != VK_SUCCESS)
        return false;
      VkCommandBufferAllocateInfo allocate{};
      allocate.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
      allocate.commandPool = pool;
      allocate.commandBufferCount = 1;
      if (api.vkAllocateCommandBuffers(task.device, &allocate, &commands) != VK_SUCCESS)
        return false;
    }
    VkCommandBufferBeginInfo begin{};
    begin.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    return api.vkBeginCommandBuffer(commands, &begin) == VK_SUCCESS;
  }
  submission_evidence start(native_task& task) noexcept override {
    if (!owner && (!begin(task) || !finish()))
      return submission_evidence::rejected_consumed;
    auto& api = task.functions;
#if GRANIT_ENABLE_GPU_PROFILING
    if (queries)
      submitted_at = std::chrono::steady_clock::now();
#endif
    VkSubmitInfo info{};
    info.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
    info.commandBufferCount = 1;
    info.pCommandBuffers = &commands;
    if (acquired) {
      info.signalSemaphoreCount = 1;
      info.pSignalSemaphores = render_signal(*acquired->chain);
    }
    const auto result = api.vkQueueSubmit(task.queue, 1, &info, fence);
    if (result == VK_ERROR_DEVICE_LOST)
      return submission_evidence::device_lost;
    if (result == VK_SUCCESS)
      return submission_evidence::accepted;
    return submission_evidence::indeterminate;
  }
  bool timed_inspect(std::uint64_t ns, evidence& out) noexcept override {
    out = inspect_fence(ns);
    return true;
  }
  evidence inspect() noexcept override { return inspect_fence(0); }
  evidence inspect_fence(std::uint64_t ns) noexcept {
    // 仅该次 fence 等待覆盖的使用在丢失时可解除。提交返回丢失本身没有此保证。
    VkResult result;
    {
      GRANIT_PROFILE_DETAIL("gpu.vk.check_fence");
      result = owner->functions.vkWaitForFences(owner->device, 1, &fence, VK_TRUE, ns);
    }
    if (result == VK_ERROR_DEVICE_LOST)
      return {caors::errc::backend_failure, true, true};
    if (result == VK_TIMEOUT)
      return {};
    if (result == VK_SUCCESS) {
#if GRANIT_ENABLE_GPU_PROFILING
      read_times();
#endif
      if (download_memory && !output->abandoned) {
        GRANIT_PROFILE_DETAIL("gpu.vk.readback");
        auto& api = owner->functions;
        void* data{};
        auto status = api.vkMapMemory(owner->device, download_memory, 0, VK_WHOLE_SIZE, 0, &data);
        if (status == VK_SUCCESS) {
          VkMappedMemoryRange range{};
          range.sType = VK_STRUCTURE_TYPE_MAPPED_MEMORY_RANGE;
          range.memory = download_memory;
          range.size = VK_WHOLE_SIZE;
          status = api.vkInvalidateMappedMemoryRanges(owner->device, 1, &range);
          if (status == VK_SUCCESS)
            output->copy(data);
          api.vkUnmapMemory(owner->device, download_memory);
        }
        if (status == VK_ERROR_DEVICE_LOST)
          return {caors::errc::backend_failure, true, true};
      }
      return {caors::errc::success, true};
    }
    return {caors::errc::backend_failure, false};
  }
  void settle(std::optional<completion_point> point) noexcept override {
    recorded_work::settle(point);
    // 只有已确认成功且可安全退休的提交才归还池。取消、丢失及重置失败沿用销毁路径。
    if (!point || !pool || owner->idle_count == owner->idle_commands.size())
      return;
    GRANIT_PROFILE_DETAIL("gpu.vk.reset_commands");
    if (owner->functions.vkResetCommandPool(owner->device, pool, 0) != VK_SUCCESS)
      return;
    if (named)
      debug_object(*owner, commands, VK_OBJECT_TYPE_COMMAND_BUFFER, nullptr);
    owner->idle_commands[owner->idle_count++] = {pool, commands};
    pool = {};
    commands = {};
  }
  void retire() noexcept override {
    if (pool) {
      GRANIT_PROFILE_DETAIL("gpu.vk.destroy_commands");
      owner->functions.vkDestroyCommandPool(owner->device, std::exchange(pool, VkCommandPool{}),
                                            nullptr);
    }
#if GRANIT_ENABLE_GPU_PROFILING
    if (queries)
      owner->functions.vkDestroyQueryPool(owner->device, std::exchange(queries, VkQueryPool{}),
                                          nullptr);
#endif
    if (!uses.empty()) {
      GRANIT_PROFILE_DETAIL("gpu.vk.release_uses");
      uses.clear();
    }
    if (fence)
      owner->functions.vkDestroyFence(owner->device, std::exchange(fence, VkFence{}), nullptr);
  }
};
}
batch make_probe() noexcept {
  return std::unique_ptr<execution>(new (std::nothrow) command_execution);
}
namespace {
// 无颜色附件用途的纹理不能切换到附件布局。录制顺序独立，统一在操作后恢复。
VkImageLayout resting_layout(const texture_desc& desc) noexcept {
  if (is_depth_format(desc.format))
    return VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
  return (desc.usage | texture_usage::render_attachment) == desc.usage
             ? VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL
             : VK_IMAGE_LAYOUT_GENERAL;
}
}
bool command_execution::stage(command_use& use, const std::byte* input) noexcept {
  auto& api = owner->functions;
  allocation* buffer{};
  if (input) {
    // 所有暂存切片采用相同的最小对齐，避免紧随小缓冲区的半浮点纹素错位。
    auto alignment = std::max<std::uint64_t>(16, owner->selected->atom);
    stage_error = memory->upload(
        use.slice, use.size, alignment,
        [&](std::uint64_t capacity, memory_account& account) -> native_resource* {
          auto* page = new (std::nothrow) allocation(*owner);
          if (!page)
            return nullptr;
          auto result = page->init({capacity, buffer_usage::copy_src, memory_intent::upload},
                                   account, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT, true);
          return granit::gpu::detail::finish(page, result);
        },
        [&](const upload_slice& slice) {
          buffer = static_cast<allocation*>(slice.page->buffer.get());
          void* dst{};
          if (api.vkMapMemory(owner->device, buffer->memory, 0, VK_WHOLE_SIZE, 0, &dst) !=
              VK_SUCCESS)
            return false;
          use.copy_input(static_cast<std::byte*>(dst) + slice.offset, input);
          // 切片不共享非一致缓存原子，刷新不能触及另一份在途上传。
          VkMappedMemoryRange range{};
          range.sType = VK_STRUCTURE_TYPE_MAPPED_MEMORY_RANGE;
          range.memory = buffer->memory;
          range.offset = slice.offset;
          range.size = slice.page->dedicated ? VK_WHOLE_SIZE : slice.reserved;
          auto status = api.vkFlushMappedMemoryRanges(owner->device, 1, &range);
          api.vkUnmapMemory(owner->device, buffer->memory);
          return status == VK_SUCCESS;
        },
        1, &rejection);
    if (stage_error != caors::errc::success)
      return false;
  } else {
    buffer = new (std::nothrow) allocation(*owner);
    if (!buffer)
      return false;
    use.staging.reset(buffer);
    auto result = buffer->init({use.size, buffer_usage::copy_dst, memory_intent::readback},
                               memory->readback, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT);
    if (result != VK_SUCCESS) {
      stage_error = granit::gpu::detail::finish(buffer, result)->code;
      return false;
    }
    download_memory = buffer->memory;
  }
  if (use.kind == access_kind::read_texture || use.kind == access_kind::upload_texture) {
    auto& target = *use.target;
    auto& native = input ? target.native : target.parent->native;
    auto mip = input ? use.region.mip : target.view.base_mip;
    auto layer = input ? use.region.layer : target.view.base_layer;
    auto resting = resting_layout(target.image);
    VkImageMemoryBarrier image{};
    image.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
    image.srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT;
    image.dstAccessMask = input ? VK_ACCESS_TRANSFER_WRITE_BIT : VK_ACCESS_TRANSFER_READ_BIT;
    // 只有首条带允许丢弃旧内容。末条带建立有效性时仍需保留此前各行。
    const bool discard = use.complete || (use.initializing && !use.region.y);
    image.oldLayout = input && discard ? VK_IMAGE_LAYOUT_UNDEFINED : resting;
    image.newLayout =
        input ? VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL : VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
    image.srcQueueFamilyIndex = image.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    image.image = static_cast<image_allocation&>(*native).handle;
    image.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, mip, 1, layer, 1};
    api.vkCmdPipelineBarrier(commands, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,
                             VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 1, &image);
    // Vulkan 的行长按纹素表达，包括暂存对齐产生的整块填充。
    const auto info = format_info(target.image.format);
    VkBufferImageCopy region{};
    region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, mip, layer, 1};
    if (input) {
      region.bufferOffset = use.slice->offset;
      region.bufferRowLength =
          static_cast<std::uint32_t>(use.pitch / info.bytes_per_block * info.block_width);
      region.imageOffset = {static_cast<std::int32_t>(use.region.x),
                            static_cast<std::int32_t>(use.region.y), 0};
      region.imageExtent = {use.region.width, use.region.height, 1};
      api.vkCmdCopyBufferToImage(commands, buffer->handle, image.image, image.newLayout, 1,
                                 &region);
    } else {
      region.bufferRowLength =
          static_cast<std::uint32_t>(output->pitch / info.bytes_per_block * info.block_width);
      region.imageExtent = {output->data.width, output->data.height, 1};
      api.vkCmdCopyImageToBuffer(commands, image.image, image.newLayout, buffer->handle, 1,
                                 &region);
    }
    image.oldLayout = image.newLayout;
    image.newLayout = resting;
    image.srcAccessMask = image.dstAccessMask;
    image.dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT;
    api.vkCmdPipelineBarrier(commands, VK_PIPELINE_STAGE_TRANSFER_BIT,
                             VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, nullptr, 0, nullptr, 1,
                             &image);
    return true;
  } else {
    transfer_barrier();
    auto handle = static_cast<allocation&>(*use.target->native).handle;
    VkBufferCopy region{input ? use.slice->offset : use.offset, input ? use.offset : 0, use.size};
    api.vkCmdCopyBuffer(commands, input ? buffer->handle : handle, input ? handle : buffer->handle,
                        1, &region);
  }
  if (!input) {
    VkMemoryBarrier host{};
    host.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
    host.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    host.dstAccessMask = VK_ACCESS_HOST_READ_BIT;
    api.vkCmdPipelineBarrier(commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT,
                             0, 1, &host, 0, nullptr, 0, nullptr);
  }
  return true;
}
void command_execution::render_barrier(bool entering) noexcept {
  // 在渲染作用域外同步传输和计算写入，覆盖没有材质组的顶点读取。
  if (entering) {
    VkMemoryBarrier b{};
    b.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
    b.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT | VK_ACCESS_SHADER_WRITE_BIT;
    b.dstAccessMask = VK_ACCESS_VERTEX_ATTRIBUTE_READ_BIT | VK_ACCESS_INDEX_READ_BIT;
    owner->functions.vkCmdPipelineBarrier(
        commands, VK_PIPELINE_STAGE_TRANSFER_BIT | VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
        VK_PIPELINE_STAGE_VERTEX_INPUT_BIT, 0, 1, &b, 0, nullptr, 0, nullptr);
  }
  if (render_inputs().empty())
    return;
  auto& api = owner->functions;
  constexpr VkPipelineStageFlags shaders =
      VK_PIPELINE_STAGE_VERTEX_SHADER_BIT | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
  if (entering) {
    VkMemoryBarrier barrier{};
    barrier.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
    barrier.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT | VK_ACCESS_SHADER_WRITE_BIT;
    barrier.dstAccessMask = VK_ACCESS_UNIFORM_READ_BIT | VK_ACCESS_SHADER_READ_BIT;
    api.vkCmdPipelineBarrier(commands,
                             VK_PIPELINE_STAGE_TRANSFER_BIT | VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                             shaders, 0, 1, &barrier, 0, nullptr, 0, nullptr);
  }
  // 在动态渲染外完成采样转换，结束后恢复队列约定的布局。
  auto inputs = render_inputs();
  for (std::size_t g = 0; g < inputs.size(); ++g) {
    auto& deps = inputs[g]->bindings->dependencies;
    for (auto it = deps.begin(); it != deps.end(); ++it) {
      auto& resource = *it;
      if (resource->kind != request_stage::texture_view)
        continue;
      auto& view = resource->view;
      VkImageMemoryBarrier image{};
      image.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
      const bool depth = is_depth_format(resource->image.format);
      const VkImageAspectFlags aspect =
          depth ? VK_IMAGE_ASPECT_DEPTH_BIT : VK_IMAGE_ASPECT_COLOR_BIT;
      image.srcAccessMask = depth ? VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT
                                  : VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
      image.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
      image.oldLayout = resting_layout(resource->image);
      image.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
      image.srcQueueFamilyIndex = image.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
      image.image = static_cast<image_allocation&>(*resource->parent->native).handle;
      VkPipelineStageFlags src = depth ? VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT |
                                             VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT
                                       : VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
      VkPipelineStageFlags dst = shaders;
      if (!entering) {
        std::swap(image.oldLayout, image.newLayout);
        std::swap(src, dst);
        image.srcAccessMask = VK_ACCESS_SHADER_READ_BIT;
        image.dstAccessMask =
            depth ? VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT |
                        VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT
                  : VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_COLOR_ATTACHMENT_READ_BIT;
      }
      // 只读视图可能部分重叠。按层和级别去重，避免重复转换同一子资源。
      for (auto layer = view.base_layer; layer < view.base_layer + view.layer_count; ++layer) {
        auto begin = view.base_mip;
        const auto end = begin + view.mip_count;
        for (auto mip = begin; mip <= end; ++mip) {
          // 遇到先前绑定或范围末尾才提交，连续多级共用一次转换。
          auto overlaps = [&](const auto& other) {
            auto& prior = other->view;
            return other->kind == request_stage::texture_view &&
                   other->parent == resource->parent && layer >= prior.base_layer &&
                   layer - prior.base_layer < prior.layer_count && mip >= prior.base_mip &&
                   mip - prior.base_mip < prior.mip_count;
          };
          if (mip != end && !(std::any_of(deps.begin(), it, overlaps) ||
                              std::ranges::any_of(inputs.first(g), [&](const auto& prior) {
                                return std::ranges::any_of(prior->bindings->dependencies, overlaps);
                              })))
            continue;
          if (begin < mip) {
            image.subresourceRange = {aspect, begin, mip - begin, layer, 1};
            api.vkCmdPipelineBarrier(commands, src, dst, 0, 0, nullptr, 0, nullptr, 1, &image);
          }
          begin = mip + 1;
        }
      }
    }
  }
}
bool command_execution::pass(pass_action action, const command_use* use, std::uint32_t x,
                             std::uint32_t y, std::uint32_t z) noexcept {
  auto& api = owner->functions;
  if (action == pass_action::end) {
    if (active == pass_kind::render) {
      api.vkCmdEndRendering(commands);
      if (presenting) {
        VkImageMemoryBarrier transition{};
        transition.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
        transition.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
        transition.oldLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        transition.newLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
        transition.srcQueueFamilyIndex = transition.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        transition.image = std::exchange(presenting, VkImage{});
        transition.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        api.vkCmdPipelineBarrier(commands, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                                 VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, 0, 0, nullptr, 0, nullptr, 1,
                                 &transition);
      }
      render_barrier(false);
    }
    return true;
  }
  if (action == pass_action::compute)
    return true;
  if (action == pass_action::draw || action == pass_action::dispatch) {
    auto pipeline = static_cast<pipeline_allocation&>(*use->target->native).handle;
    if (action == pass_action::draw) {
      auto clip = use->clip;
      VkRect2D rect{{static_cast<std::int32_t>(clip.x), static_cast<std::int32_t>(clip.y)},
                    {clip.width, clip.height}};
      api.vkCmdSetScissor(commands, 0, 1, &rect);
      api.vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline);
      if (!render_inputs().empty()) {
        auto& layout = *use->target->bindings->dependencies.front();
        auto handle = static_cast<binding_allocation&>(*layout.native).pipeline;
        std::uint32_t index = 0;
        std::span<const std::uint32_t> offsets = use->offsets;
        for (auto& input : render_inputs()) {
          auto set = static_cast<binding_allocation&>(*input->native).set;
          auto count = static_cast<std::uint32_t>(input->bindings->dynamic.size());
          api.vkCmdBindDescriptorSets(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, handle, index++, 1,
                                      &set, count, count ? offsets.data() : nullptr);
          offsets = offsets.subspan(count);
        }
      }
      for (std::uint32_t i = 0; i < use->streams.size(); ++i) {
        auto& s = use->streams[i];
        auto buffer = static_cast<allocation&>(*s.buffer->native).handle;
        VkDeviceSize offset = s.offset;
        api.vkCmdBindVertexBuffers(commands, i, 1, &buffer, &offset);
      }
      if (use->indices.buffer) {
        auto index = static_cast<allocation&>(*use->indices.buffer->native).handle;
        api.vkCmdBindIndexBuffer(commands, index, use->indices.offset,
                                 use->index_type == index_format::uint16 ? VK_INDEX_TYPE_UINT16
                                                                         : VK_INDEX_TYPE_UINT32);
        api.vkCmdDrawIndexed(commands, x, y, z, 0, 0);
      } else
        api.vkCmdDraw(commands, x, y, use->streams.empty() ? 0 : z, 0);
    } else {
      VkMemoryBarrier barrier{};
      barrier.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
      barrier.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT | VK_ACCESS_SHADER_WRITE_BIT;
      barrier.dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT;
      api.vkCmdPipelineBarrier(
          commands,
          VK_PIPELINE_STAGE_TRANSFER_BIT | VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT |
              VK_PIPELINE_STAGE_VERTEX_INPUT_BIT | VK_PIPELINE_STAGE_VERTEX_SHADER_BIT |
              VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
          VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 1, &barrier, 0, nullptr, 0, nullptr);
      auto& layout = *use->target->bindings->dependencies.front();
      auto handle = static_cast<binding_allocation&>(*layout.native).pipeline;
      api.vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_COMPUTE, pipeline);
      if (use->source) {
        auto set = static_cast<binding_allocation&>(*use->source->native).set;
        api.vkCmdBindDescriptorSets(commands, VK_PIPELINE_BIND_POINT_COMPUTE, handle, 0, 1, &set,
                                    static_cast<std::uint32_t>(use->offsets.size()),
                                    use->offsets.data());
      }
      api.vkCmdDispatch(commands, x, y, z);
    }
    return true;
  }
  render_barrier(true);
  auto& target = *use->target;
  auto& view = target.view;
  bool load = action == pass_action::load;
  VkImageMemoryBarrier image{};
  image.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
  image.srcQueueFamilyIndex = image.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
  bool depth_only = target.image.format == texture_format::depth32_float;
  VkRenderingAttachmentInfo color{};
  if (!depth_only) {
    image.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    image.dstAccessMask =
        VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    // 每个窗口绘制段结束都恢复呈现布局，后续加载须从该布局转换。
    image.oldLayout = !load          ? VK_IMAGE_LAYOUT_UNDEFINED
                      : target.chain ? VK_IMAGE_LAYOUT_PRESENT_SRC_KHR
                                     : VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    image.newLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    image.image = static_cast<image_allocation&>(*target.parent->native).handle;
    if (target.chain)
      presenting = image.image;
    image.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, view.base_mip, 1, view.base_layer, 1};
    api.vkCmdPipelineBarrier(commands, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                             VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, 0, 0, nullptr, 0,
                             nullptr, 1, &image);
    color.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
    color.imageView = static_cast<view_allocation&>(*target.native).handle;
    color.imageLayout = image.newLayout;
    color.loadOp = load ? VK_ATTACHMENT_LOAD_OP_LOAD : VK_ATTACHMENT_LOAD_OP_CLEAR;
    color.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
  }
  VkRenderingInfo info{};
  info.sType = VK_STRUCTURE_TYPE_RENDERING_INFO;
  auto& extent = info.renderArea.extent;
  extent = {std::max(1u, target.image.width >> view.base_mip),
            std::max(1u, target.image.height >> view.base_mip)};
  info.layerCount = 1;
  if (!depth_only) {
    info.colorAttachmentCount = 1;
    info.pColorAttachments = &color;
  }
  VkRenderingAttachmentInfo depth{};
  if (depth_only || use->depth) {
    auto& depth_view = depth_only ? target : *use->depth;
    bool preserve = use->depth_load == attachment_load::load;
    // 深度读写可发生在早测或晚测阶段，清除也要等前一次使用结束。
    constexpr auto stages =
        VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
    image.srcAccessMask = VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
    image.dstAccessMask =
        VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
    image.newLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
    image.oldLayout = preserve ? image.newLayout : VK_IMAGE_LAYOUT_UNDEFINED;
    image.image = static_cast<image_allocation&>(*depth_view.parent->native).handle;
    image.subresourceRange = {VK_IMAGE_ASPECT_DEPTH_BIT, depth_view.view.base_mip, 1,
                              depth_view.view.base_layer, 1};
    api.vkCmdPipelineBarrier(commands, stages, stages, 0, 0, nullptr, 0, nullptr, 1, &image);
    depth.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
    depth.imageView = static_cast<view_allocation&>(*depth_view.native).handle;
    depth.imageLayout = image.newLayout;
    depth.loadOp = preserve ? VK_ATTACHMENT_LOAD_OP_LOAD : VK_ATTACHMENT_LOAD_OP_CLEAR;
    depth.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    depth.clearValue.depthStencil.depth = use->depth_clear;
    info.pDepthAttachment = &depth;
  }
  api.vkCmdBeginRendering(commands, &info);
  // 与 WebGPU 一致，裁剪空间的正 Y 指向图像上方。
  VkViewport viewport{0,
                      static_cast<float>(extent.height),
                      static_cast<float>(extent.width),
                      -static_cast<float>(extent.height),
                      0,
                      1};
  api.vkCmdSetViewport(commands, 0, 1, &viewport);
  return true;
}
void command_execution::transfer_barrier() noexcept {
  auto& api = owner->functions;
  // 同步整个缓冲区，覆盖此前的传输和计算读写。
  VkMemoryBarrier barrier{};
  barrier.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
  barrier.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT | VK_ACCESS_SHADER_WRITE_BIT;
  barrier.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT;
  api.vkCmdPipelineBarrier(commands,
                           VK_PIPELINE_STAGE_TRANSFER_BIT | VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT |
                               VK_PIPELINE_STAGE_VERTEX_INPUT_BIT |
                               VK_PIPELINE_STAGE_VERTEX_SHADER_BIT |
                               VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                           VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 1, &barrier, 0, nullptr, 0, nullptr);
}
void command_execution::encode(const command_use& use, std::uint64_t start) noexcept {
  auto& api = owner->functions;
  transfer_barrier();
  auto handle = [](const retained& r) { return static_cast<allocation&>(*r->native).handle; };
  if (use.source) {
    VkBufferCopy region{start, use.offset, use.size};
    api.vkCmdCopyBuffer(commands, handle(use.source), handle(use.target), 1, &region);
  } else
    api.vkCmdFillBuffer(commands, handle(use.target), use.offset, use.size, 0);
}
std::unique_ptr<recorded_work> begin_commands(native_task& task) noexcept {
  std::unique_ptr<command_execution> work(new (std::nothrow) command_execution);
  if (!work || !work->begin(task))
    return {};
  return work;
}

} // namespace granit::gpu::detail
