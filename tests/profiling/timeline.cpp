// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

// 独立实验进程。等待队列仅为取得对照真值，不能用于运行库。
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string_view>
#include <thread>
#include <vector>
#include <vulkan/vulkan.h>

namespace {
std::atomic<unsigned> writes{};
bool inject_loss{};
void write_time(VkCommandBuffer cmd, VkPipelineStageFlagBits stage, VkQueryPool pool,
                uint32_t index) {
  ++writes;
  vkCmdWriteTimestamp(cmd, stage, pool, index);
}
VkResult read_time(VkDevice device, VkQueryPool pool, uint32_t first, uint32_t count, size_t bytes,
                   void* out, VkDeviceSize stride, VkQueryResultFlags flags) {
  // 只在探针对 Tracy 的回读接口注入错误，真实设备仍能执行后续对照轮次。
  if (inject_loss && (flags & VK_QUERY_RESULT_WITH_AVAILABILITY_BIT)) {
    std::memset(out, 0, bytes);
    std::printf("injected VK_ERROR_DEVICE_LOST first=%u count=%u\n", first, count);
    return VK_ERROR_DEVICE_LOST;
  }
  auto result = vkGetQueryPoolResults(device, pool, first, count, bytes, out, stride, flags);
  if ((flags & VK_QUERY_RESULT_WITH_AVAILABILITY_BIT) && result >= 0) {
    std::printf("first=%u count=%u ready=", first, count);
    for (unsigned i = 0; i < count; ++i)
      std::printf("%d", int(static_cast<uint64_t*>(out)[i * 2 + 1] != 0));
    std::puts("");
  }
  return result;
}
void check(VkResult result) {
  if (result != VK_SUCCESS) {
    std::fprintf(stderr, "VkResult %d\n", int(result));
    std::exit(2);
  }
}
}
#define vkCmdWriteTimestamp write_time
#define vkGetQueryPoolResults read_time
#include <tracy/TracyVulkan.hpp>
#undef vkCmdWriteTimestamp
#undef vkGetQueryPoolResults

int main(int argc, char** argv) {
  using namespace std::chrono_literals;
  const std::string_view mode = argc > 1 ? argv[1] : "normal";
  if (mode != "normal" && mode != "calibrated" && mode != "reverse" && mode != "drop" &&
      mode != "reconnect" && mode != "fault")
    return 1;
  auto until = std::chrono::steady_clock::now() + 10s;
  while (!TracyIsConnected && std::chrono::steady_clock::now() < until)
    std::this_thread::sleep_for(10ms);
  if (!TracyIsConnected)
    return 3;
  VkInstance instance{};
  VkInstanceCreateInfo instance_info{};
  instance_info.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
  check(vkCreateInstance(&instance_info, nullptr, &instance));
  uint32_t count{};
  check(vkEnumeratePhysicalDevices(instance, &count, nullptr));
  if (!count)
    return 4;
  std::vector<VkPhysicalDevice> devices(count);
  check(vkEnumeratePhysicalDevices(instance, &count, devices.data()));
  auto physical = devices.front();
  vkGetPhysicalDeviceQueueFamilyProperties(physical, &count, nullptr);
  std::vector<VkQueueFamilyProperties> families(count);
  vkGetPhysicalDeviceQueueFamilyProperties(physical, &count, families.data());
  unsigned family{};
  while (family < count && (!(families[family].queueFlags & VK_QUEUE_GRAPHICS_BIT) ||
                            !families[family].timestampValidBits))
    ++family;
  if (family == count)
    return 5;
  VkPhysicalDeviceProperties props{};
  vkGetPhysicalDeviceProperties(physical, &props);
  std::printf("%s bits=%u period=%g\n", props.deviceName, families[family].timestampValidBits,
              props.limits.timestampPeriod);
  float priority = 1;
  VkDeviceQueueCreateInfo qi{};
  qi.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO;
  qi.queueFamilyIndex = family;
  qi.queueCount = 1;
  qi.pQueuePriorities = &priority;
  VkDeviceCreateInfo di{};
  di.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO;
  di.queueCreateInfoCount = 1;
  di.pQueueCreateInfos = &qi;
  const char* ext = VK_EXT_CALIBRATED_TIMESTAMPS_EXTENSION_NAME;
  if (mode == "calibrated") {
    di.enabledExtensionCount = 1;
    di.ppEnabledExtensionNames = &ext;
  }
  VkDevice device{};
  check(vkCreateDevice(physical, &di, nullptr, &device));
  VkQueue queue{};
  vkGetDeviceQueue(device, family, 0, &queue);
  VkCommandPool pools[3]{};
  VkCommandBuffer commands[3]{};
  for (unsigned i = 0; i < 3; ++i) {
    VkCommandPoolCreateInfo ci{};
    ci.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
    ci.queueFamilyIndex = family;
    ci.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    check(vkCreateCommandPool(device, &ci, nullptr, &pools[i]));
    VkCommandBufferAllocateInfo ai{};
    ai.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
    ai.commandPool = pools[i];
    ai.commandBufferCount = 1;
    check(vkAllocateCommandBuffers(device, &ai, &commands[i]));
  }
  auto begin = [](VkCommandBuffer cmd) {
    VkCommandBufferBeginInfo info{};
    info.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    check(vkBeginCommandBuffer(cmd, &info));
  };
  auto submit = [&](VkCommandBuffer cmd) {
    VkSubmitInfo info{};
    info.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
    info.commandBufferCount = 1;
    info.pCommandBuffers = &cmd;
    check(vkQueueSubmit(queue, 1, &info, VK_NULL_HANDLE));
    check(vkQueueWaitIdle(queue));
  };
  auto scratch = commands[2];
  auto ctx = mode == "calibrated"
                 ? TracyVkContextCalibrated(
                       physical, device, queue, scratch,
                       reinterpret_cast<PFN_vkGetPhysicalDeviceCalibrateableTimeDomainsEXT>(
                           vkGetInstanceProcAddr(instance,
                                                 "vkGetPhysicalDeviceCalibrateableTimeDomainsEXT")),
                       reinterpret_cast<PFN_vkGetCalibratedTimestampsEXT>(
                           vkGetDeviceProcAddr(device, "vkGetCalibratedTimestampsEXT")))
                 : TracyVkContext(physical, device, queue, scratch);
  inject_loss = mode == "fault";
  writes = 0;
  auto record = [&](unsigned i) {
    auto cmd = commands[i];
    begin(cmd);
    if (!i) {
      TracyVkZone(ctx, cmd, "A");
      {
        TracyVkZone(ctx, cmd, "child");
      }
    } else {
      TracyVkZone(ctx, cmd, "B");
    }
    check(vkEndCommandBuffer(cmd));
  };
  std::thread(record, 0).join();
  record(1);
  auto collect = [&]() {
    begin(scratch);
    TracyVkCollect(ctx, scratch);
    check(vkEndCommandBuffer(scratch));
    submit(scratch);
  };
  if (mode == "reconnect") {
    // 旧连接只录制 A、B。断开后再提交，观察迟到的时间戳是否污染新会话。
    auto limit = std::chrono::steady_clock::now() + 18s;
    while (TracyIsConnected && std::chrono::steady_clock::now() < limit)
      std::this_thread::sleep_for(10ms);
    if (TracyIsConnected)
      return 6;
    std::puts("disconnected");
    submit(commands[0]);
    submit(commands[1]);
    limit = std::chrono::steady_clock::now() + 18s;
    while (!TracyIsConnected && std::chrono::steady_clock::now() < limit)
      std::this_thread::sleep_for(10ms);
    if (!TracyIsConnected)
      return 7;
    std::puts("reconnected");
    collect();
    begin(commands[1]);
    {
      TracyVkZone(ctx, commands[1], "new-session");
    }
    check(vkEndCommandBuffer(commands[1]));
    submit(commands[1]);
  } else if (mode == "normal" || mode == "calibrated" || mode == "fault") {
    submit(commands[0]);
    submit(commands[1]);
  } else {
    submit(commands[1]);
    collect();
    if (mode == "reverse")
      submit(commands[0]);
    else
      check(vkResetCommandBuffer(commands[0], 0));
  }
  collect();
  collect();
  std::printf("native-writes=%u\n", writes.load());
  TracyVkDestroy(ctx);
  // 自有 Query 的独立轮次。丢弃 A 时只读取 B，不顺序扫描未提交的槽。
  VkQueryPoolCreateInfo query{};
  query.sType = VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO;
  query.queryType = VK_QUERY_TYPE_TIMESTAMP;
  query.queryCount = 6;
  VkQueryPool pool{};
  check(vkCreateQueryPool(device, &query, nullptr, &pool));
  writes = 0;
  for (unsigned i = 0; i < 2; ++i) {
    auto cmd = commands[i];
    begin(cmd);
    vkCmdResetQueryPool(cmd, pool, i * 4, i ? 2 : 4);
    write_time(cmd, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, pool, i * 4);
    if (!i) {
      write_time(cmd, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, pool, 1);
      write_time(cmd, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, pool, 2);
    }
    write_time(cmd, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, pool, i ? 5 : 3);
    check(vkEndCommandBuffer(cmd));
  }
  if (mode == "normal" || mode == "calibrated" || mode == "fault" || mode == "reconnect")
    submit(commands[0]);
  submit(commands[1]);
  uint64_t ticks[6]{};
  check(vkGetQueryPoolResults(device, pool, 4, 2, 16, ticks + 4, 8, VK_QUERY_RESULT_64_BIT));
  if (mode == "reverse")
    submit(commands[0]);
  if (mode != "drop")
    check(vkGetQueryPoolResults(device, pool, 0, 4, 32, ticks, 8, VK_QUERY_RESULT_64_BIT));
  std::printf("own-writes=%u B=%llu..%llu\n", writes.load(),
              static_cast<unsigned long long>(ticks[4]), static_cast<unsigned long long>(ticks[5]));
  // 复用已消费的 B 槽，先重置再写入。
  submit(commands[1]);
  check(vkGetQueryPoolResults(device, pool, 4, 2, 16, ticks + 4, 8, VK_QUERY_RESULT_64_BIT));
  std::printf("reuse B=%llu..%llu\n", static_cast<unsigned long long>(ticks[4]),
              static_cast<unsigned long long>(ticks[5]));
  vkDestroyQueryPool(device, pool, nullptr);
  for (auto p : pools)
    vkDestroyCommandPool(device, p, nullptr);
  vkDestroyDevice(device, nullptr);
  vkDestroyInstance(instance, nullptr);
}
