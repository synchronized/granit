// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include "device.h"
#include <cstring>
#include <limits>

namespace granit::gpu::detail {
namespace {
using caors::errc;
// 小端封装，依次保存后端与版本、指针宽度、驱动版本、负载长度和校验值。
constexpr std::size_t prefix = 24;
constexpr std::uint32_t signature = 0x014b5647;
std::uint32_t read_word(const std::byte* p) noexcept {
  std::uint32_t value{};
  for (unsigned i = 0; i < 4; ++i)
    value |= std::to_integer<std::uint32_t>(p[i]) << (8 * i);
  return value;
}
void write_word(std::byte* p, std::uint32_t value) noexcept {
  for (unsigned i = 0; i < 4; ++i)
    p[i] = static_cast<std::byte>((value >> (8 * i)) & 255);
}
std::uint64_t checksum(std::span<const std::byte> data) noexcept {
  std::uint64_t hash = 14695981039346656037ULL;
  for (auto b : data)
    hash = (hash ^ std::to_integer<unsigned>(b)) * 1099511628211ULL;
  return hash;
}
VkPhysicalDeviceProperties properties(native_task& task) noexcept {
  VkPhysicalDeviceProperties p{};
  task.selected->functions.vkGetPhysicalDeviceProperties(task.selected->physical, &p);
  return p;
}
bool compatible(const VkPhysicalDeviceProperties& p, std::span<const std::byte> bytes) noexcept {
  if (bytes.size() < prefix + 32)
    return false;
  auto* header = bytes.data();
  auto* data = header + prefix;
  if (read_word(header) != signature || read_word(header + 4) != sizeof(void*) ||
      read_word(header + 8) != p.driverVersion || read_word(header + 12) != bytes.size() - prefix ||
      read_word(data) != 32 || read_word(data + 4) != VK_PIPELINE_CACHE_HEADER_VERSION_ONE ||
      read_word(data + 8) != p.vendorID || read_word(data + 12) != p.deviceID ||
      std::memcmp(data + 16, p.pipelineCacheUUID, VK_UUID_SIZE) != 0)
    return false;
  auto expected = read_word(header + 16) | (std::uint64_t(read_word(header + 20)) << 32);
  return expected == checksum(bytes.subspan(prefix));
}
}

caors::errc import_driver_cache(native_task& task, std::span<const std::byte> bytes) noexcept {
  if (!task.cache)
    return errc::unsupported;
  if (!compatible(properties(task), bytes))
    return errc::invalid_argument;
  VkPipelineCacheCreateInfo info{};
  info.sType = VK_STRUCTURE_TYPE_PIPELINE_CACHE_CREATE_INFO;
  info.initialDataSize = bytes.size() - prefix;
  info.pInitialData = bytes.data() + prefix;
  VkPipelineCache source{};
  auto& api = task.functions;
  if (api.vkCreatePipelineCache(task.device, &info, nullptr, &source) != VK_SUCCESS)
    return errc::backend_failure;
  auto result = api.vkMergePipelineCaches(task.device, task.cache, 1, &source);
  api.vkDestroyPipelineCache(task.device, source, nullptr);
  return result == VK_SUCCESS ? errc::success : errc::backend_failure;
}

caors::result<caors::byte_buffer> export_driver_cache(native_task& task) noexcept {
  if (!task.cache)
    return caors::unexpected{caors::error{errc::unsupported}};
  auto get = task.functions.vkGetPipelineCacheData;
  std::size_t size{};
  if (get(task.device, task.cache, &size, nullptr) != VK_SUCCESS || size < 32)
    return caors::unexpected{caors::error{errc::backend_failure}};
  if (size > UINT32_MAX || size > std::numeric_limits<std::size_t>::max() - prefix)
    return caors::unexpected{caors::error{errc::out_of_memory}};
  caors::byte_buffer bytes;
#if defined(__cpp_exceptions)
  try {
#endif
    bytes.resize_uninitialized(prefix + size);
#if defined(__cpp_exceptions)
  } catch (...) {
    return caors::unexpected{caors::error{errc::out_of_memory}};
  }
#endif
  auto* header = bytes.data();
  if (get(task.device, task.cache, &size, header + prefix) != VK_SUCCESS ||
      size != bytes.size() - prefix)
    return caors::unexpected{caors::error{errc::backend_failure}};
  write_word(header, signature);
  write_word(header + 4, sizeof(void*));
  write_word(header + 8, properties(task).driverVersion);
  write_word(header + 12, static_cast<std::uint32_t>(size));
  auto hash = checksum(bytes.view().subspan(prefix));
  write_word(header + 16, static_cast<std::uint32_t>(hash));
  write_word(header + 20, static_cast<std::uint32_t>(hash >> 32));
  return bytes;
}
} // namespace granit::gpu::detail
