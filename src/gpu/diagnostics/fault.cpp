// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include <granit/gpu/device.h>

#include <algorithm>
#include <charconv>

namespace granit::gpu {
namespace {
std::string_view name(close_fault fault) noexcept {
  switch (fault) {
  case close_fault::none:
    return "none";
  case close_fault::backend_failure:
    return "backend_failure";
  case close_fault::admission_unknown:
    return "admission_unknown";
  case close_fault::device_lost:
    return "device_lost";
  case close_fault::completion_failed:
    return "completion_failed";
  }
  return "unknown";
}

std::string_view name(close_blocker blocker) noexcept {
  switch (blocker) {
  case close_blocker::none:
    return "none";
  case close_blocker::initialization:
    return "initialization";
  case close_blocker::callback:
    return "callback";
  case close_blocker::execution:
    return "execution";
  case close_blocker::cleanup:
    return "cleanup";
  case close_blocker::safety:
    return "safety";
  case close_blocker::recording:
    return "recording";
  case close_blocker::frame_lease:
    return "frame_lease";
  case close_blocker::mapping_lease:
    return "mapping_lease";
  }
  return "unknown";
}
} // namespace

std::string_view close_progress::format_fault(std::span<char> storage) const noexcept {
  if (first_ == close_fault::none)
    return {};
  char code[16];
  auto [end, error] = std::to_chars(code, code + sizeof(code), static_cast<int>(code_));
  if (error != std::errc{})
    return {};
  // 先检查整份报告能否写入，避免截断后漏掉迟到丢失或尚未排空的事实。
  const std::string_view parts[] = {"first=",        name(first_),
                                    " code=",        {code, end},
                                    " device_lost=", lost_ ? "true" : "false",
                                    " blocked_on=",  name(blocker_),
                                    " drained=",     done_ ? "true" : "false"};
  std::size_t size = 0;
  for (auto part : parts)
    size += part.size();
  if (storage.size() < size)
    return {};
  auto out = storage.data();
  for (auto part : parts)
    out = std::copy(part.begin(), part.end(), out);
  return {storage.data(), size};
}
} // namespace granit::gpu
