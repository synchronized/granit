// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once

#include <caors/diagnostics/logger.h>

#include <cstdint>
#include <string_view>

namespace granit::gpu::detail {

// 由调用方提供设备代及代内唯一的操作号。未入队的操作也需要身份，不能复用提交序号。
struct operation_id {
  std::uint64_t device;
  std::uint64_t operation;
  bool operator==(const operation_id&) const = default;
};

enum class backend_failure {
  rejected,
  invalid_shader,
  resource_failed,
  initialization_failed,
  device_failure,
  admission_unknown,
  registration_failed,
  delivery_failed,
  submission_lost,
  device_lost,
};

struct backend_error {
  operation_id id;
  backend_failure reason;

  [[nodiscard]] constexpr std::string_view name() const noexcept {
    switch (reason) {
    case backend_failure::invalid_shader:
      return "invalid_shader";
    case backend_failure::resource_failed:
      return "resource_failed";
    case backend_failure::initialization_failed:
      return "initialization_failed";
    case backend_failure::device_failure:
      return "device_failure";
    case backend_failure::rejected:
      return "submission_rejected";
    case backend_failure::admission_unknown:
      return "admission_unknown";
    case backend_failure::registration_failed:
      return "registration_failed";
    case backend_failure::delivery_failed:
      return "delivery_failed";
    case backend_failure::submission_lost:
      return "submission_lost";
    case backend_failure::device_lost:
      return "device_lost";
    }
    return "unknown";
  }

  // 由 Caors 在每次发射期间保活宿主路由。耗尽后放弃诊断，不复用身份。
  void emit() const noexcept {
    static constinit caors::logger channel{"granit.gpu"};
    if (id.device && id.operation)
      log_to(&channel);
  }

  // 仅在业务结果已保存后尝试投递。上下文复制数值，日志不持有设备或执行记录。
  void log_to(const caors::logger* logger) const noexcept {
    if (logger) {
      caors::log_message message{caors::log_level::error};
      message.category = "granit.gpu";
      message.source = name();
      message.context = {id.device, id.operation};
      message.text = "GPU backend failure";
      logger->write(message);
    }
  }
};

} // namespace granit::gpu::detail
