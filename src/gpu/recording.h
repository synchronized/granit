// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once
#include "bindings.h"
#include "timeline.h"
#include <atomic>

namespace granit::gpu::detail {
enum class access_kind {
  upload,
  read_buffer,
  read_texture,
  transfer,
  clear_attachment,
  load_attachment,
  draw,
  dispatch
};
enum class pass_kind { outside, render, compute, failed };
struct command_use {
  access_kind kind{access_kind::transfer};
  retained source, target;
  std::unique_ptr<native_resource> staging;
  std::uint64_t start{};
  std::uint64_t offset{}, size{};
};
struct recorded_work : execution {
  std::vector<command_use> uses;
  pass_kind active{};
  // 由开始通道时的访问记录保活，后续绘制不得重新从公开身份查找。
  const resource_record* render_inputs{};
  resource_record* acquired{};
  texture_format attachment_format{};
  std::uint32_t max_groups[3]{};
  bool rendering{};
  virtual bool stage(command_use&, const std::byte*) noexcept = 0;
  virtual bool pass(pass_action, const command_use*, std::uint32_t, std::uint32_t,
                    std::uint32_t) noexcept = 0;
  virtual void encode(const command_use&, std::uint64_t) noexcept = 0;
  virtual bool finish() noexcept = 0;
  virtual bool quiet() const noexcept { return true; }
};
std::unique_ptr<recorded_work> begin_commands(native_task&) noexcept;

// 宿主持有节点，工作线程只发布归还信号，避免在工作线程释放原生依赖。
struct recording {
  resources* table{};
  std::atomic<bool> stopped{}, returned{};
  batch work;
  recorded_work& commands() noexcept { return static_cast<recorded_work&>(**work); }
};
}
