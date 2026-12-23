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
std::string_view name(request_stage value) noexcept {
  switch (value) {
  case request_stage::instance:
    return "instance";
  case request_stage::adapter:
    return "adapter";
  case request_stage::device:
    return "device";
  case request_stage::queue:
    return "queue";
  case request_stage::delivery:
    return "delivery";
  case request_stage::buffer:
    return "buffer";
  case request_stage::texture:
    return "texture";
  case request_stage::texture_view:
    return "texture_view";
  case request_stage::sampler:
    return "sampler";
  case request_stage::shader_module:
    return "shader_module";
  case request_stage::bind_group_layout:
    return "bind_group_layout";
  case request_stage::bind_group:
    return "bind_group";
  case request_stage::pipeline_layout:
    return "pipeline_layout";
  case request_stage::compute_pipeline:
    return "compute_pipeline";
  case request_stage::graphics_pipeline:
    return "graphics_pipeline";
  case request_stage::swapchain:
    return "swapchain";
  case request_stage::mapping:
    return "mapping";
  }
  return "unknown";
}

std::string_view name(request_issue value) noexcept {
  switch (value) {
  case request_issue::none:
    return "none";
  case request_issue::closed:
    return "closed";
  case request_issue::empty:
    return "empty";
  case request_issue::already_taken:
    return "already_taken";
  case request_issue::adapter_consumed:
    return "adapter_consumed";
  case request_issue::wrong_shader_target:
    return "wrong_shader_target";
  case request_issue::invalid_shader:
    return "invalid_shader";
  case request_issue::budget_limit:
    return "budget_limit";
  case request_issue::warmup_full:
    return "warmup_full";
  case request_issue::texture_dimension_limit:
    return "texture_dimension_limit";
  case request_issue::texture_layer_limit:
    return "texture_layer_limit";
  }
  return "unknown";
}

std::string_view name(submit_status value) noexcept {
  switch (value) {
  case submit_status::rejected_reusable:
    return "rejected_reusable";
  case submit_status::rejected_consumed:
    return "rejected_consumed";
  case submit_status::accepted:
    return "accepted";
  case submit_status::indeterminate:
    return "indeterminate";
  }
  return "unknown";
}

std::string_view name(submit_issue value) noexcept {
  switch (value) {
  case submit_issue::none:
    return "none";
  case submit_issue::empty_command:
    return "empty_command";
  case submit_issue::wrong_queue:
    return "wrong_queue";
  case submit_issue::closed:
    return "closed";
  case submit_issue::capacity:
    return "capacity";
  case submit_issue::allocation_failed:
    return "allocation_failed";
  case submit_issue::sequence_exhausted:
    return "sequence_exhausted";
  case submit_issue::uninitialized_read:
    return "uninitialized_read";
  case submit_issue::expired_image:
    return "expired_image";
  case submit_issue::backend_failure:
    return "backend_failure";
  case submit_issue::device_lost:
    return "device_lost";
  case submit_issue::admission_unknown:
    return "admission_unknown";
  }
  return "unknown";
}

// 每个数字的视图只在本次拼接中使用，足以容纳最大 64 位十进制数。
struct number {
  char text[24];
  std::string_view operator()(auto value) noexcept {
    auto result = std::to_chars(text, text + sizeof(text), value);
    return {text, result.ptr};
  }
};

std::string_view report(std::span<char> storage, std::span<const std::string_view> parts) noexcept {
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
} // namespace

std::string_view request_error::format_fault(std::span<char> storage) const noexcept {
  number code, need, limit, row, col;
  const std::string_view parts[] = {"stage=",         name(stage),    " issue=",
                                    name(issue),      " code=",       code(reason.code().value()),
                                    " required=",     need(required), " available=",
                                    limit(available), " line=",       row(line),
                                    " column=",       col(column)};
  return report(storage, parts);
}

std::string_view submit_receipt::format_fault(std::span<char> storage) const noexcept {
  if (accepted())
    return {};
  number code;
  const std::string_view parts[] = {
      "status=", name(status), " issue=", name(issue), " code=", code(reason.code().value())};
  return report(storage, parts);
}

std::string_view close_progress::format_fault(std::span<char> storage) const noexcept {
  if (first_ == close_fault::none)
    return {};
  number code;
  // 先检查整份报告能否写入，避免截断后漏掉迟到丢失或尚未排空的事实。
  const std::string_view parts[] = {"first=",        name(first_),
                                    " code=",        code(static_cast<int>(code_)),
                                    " device_lost=", lost_ ? "true" : "false",
                                    " blocked_on=",  name(blocker_),
                                    " drained=",     done_ ? "true" : "false"};
  return report(storage, parts);
}
} // namespace granit::gpu
