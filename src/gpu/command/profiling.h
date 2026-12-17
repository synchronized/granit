// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once
#include <algorithm>
#include <atomic>
#include <cmath>
#include <granit/gpu/device.h>
#include <memory>
#include <mutex>
#include <type_traits>

namespace granit::gpu::detail {
struct native_task;
profile_capabilities timestamp_caps(native_task&) noexcept;

// 一次录制独占查询池。只在回读期间借用来源，禁止跨池拼接时间戳。
struct measurements;
struct timestamp_reading {
  const measurements* source;
  std::uint64_t ticks;
};

// 窄计数器只有在提交至完成观察的上界短于一次回绕时才可解释。
inline std::optional<std::chrono::nanoseconds>
elapsed_ticks(timestamp_reading start, timestamp_reading finish, unsigned bits, double period,
              std::chrono::nanoseconds upper) noexcept {
  if (!bits || bits > 64 || !std::isfinite(period) || period <= 0 || upper.count() < 0)
    return {};
  if (!start.source || start.source != finish.source)
    return {};
  auto begin = start.ticks;
  auto end = finish.ticks;
  auto ticks = end - begin;
  if (bits < 64) {
    auto range = std::uint64_t{1} << bits;
    if (double(upper.count()) >= double(range) * period)
      return {};
    ticks &= range - 1;
  } else if (end < begin)
    return {};
  auto ns = double(ticks) * period;
  if (ns >= double(INT64_MAX) || ns > double(upper.count()) + period)
    return {};
  return std::chrono::nanoseconds{std::llround(ns)};
}

struct profile_state {
  static constexpr unsigned ready_limit = 1024, block_limit = 32, per_block = 64;
  std::mutex mutex;
  std::atomic<bool> enabled{};
  profile_options options{};
  profile_statistics stats{};
  capture_id id{};
  std::uint64_t sequence{};
  unsigned head{}, blocks{};
  std::unique_ptr<profile_sample[]> ready;
  void count(std::uint64_t& n) noexcept {
    if (n == UINT64_MAX)
      stats.saturated = true;
    else
      ++n;
  }
  void stop() noexcept {
    std::lock_guard lock(mutex);
    stats.capturing = false;
    enabled.store(false);
  }
  profile_batch collect(std::span<profile_sample> out) noexcept {
    std::lock_guard lock(mutex);
    std::size_t n{};
    while (n < out.size() && stats.ready_samples) {
      out[n++] = ready[head];
      head = (head + 1) % ready_limit;
      --stats.ready_samples;
    }
    return {n, stats.ready_samples != 0};
  }
};

// 每个录制器独占一个有界块。未提交命令在宿主归还时结算，提交后随时间线退休。
struct measurements {
  profile_state* owner{};
  std::unique_ptr<profile_sample[]> data;
  unsigned used{}, current{}, pass{};
  std::uint64_t execution{};
  bool settled{};
  ~measurements() { publish({}); }
  // 调用时持有设备采集锁。通道内部不能再发 Vulkan Reset，因此可提前占用块。
  bool claim(profile_state& p) noexcept {
    if (!data && p.blocks < p.block_limit) {
      data.reset(new (std::nothrow) profile_sample[p.per_block]);
      if (data)
        ++p.blocks;
    }
    return bool(data);
  }
  bool prepare_custom() noexcept {
    if (!owner || !owner->enabled.load())
      return false;
    std::lock_guard lock(owner->mutex);
    return owner->stats.capturing && owner->options.custom && claim(*owner);
  }
  unsigned reserve(profile_kind kind, std::string_view label, bool supported) noexcept {
    if (!owner || !owner->enabled.load())
      return 0;
    auto& p = *owner;
    std::lock_guard lock(p.mutex);
    if (!p.stats.capturing || !(kind == profile_kind::custom_scope ? p.options.custom
                                : kind == profile_kind::execution  ? p.options.executions
                                                                   : p.options.passes))
      return 0;
    if (!supported || !claim(p) || used == p.per_block || p.sequence == UINT64_MAX) {
      p.count(p.stats.skipped_scopes);
      return 0;
    }
    auto& sample = data[used];
    sample.kind = kind;
    sample.capture = p.id;
    sample.scope = ++p.sequence;
    sample.execution = execution;
    if (current && data[current - 1].capture == p.id)
      sample.parent = data[current - 1].scope;
    std::copy_n(label.begin(), std::min(label.size(), sample.name.size() - 1), sample.name.begin());
    p.count(p.stats.accepted_scopes);
    ++p.stats.pending_scopes;
    p.stats.peak_pending = std::max(p.stats.peak_pending, p.stats.pending_scopes);
    return ++used;
  }
  template <class Observer = std::nullptr_t>
  void publish(std::optional<completion_point> point, Observer after_enqueue = {}) noexcept {
    if (!data || settled)
      return;
    settled = true;
    auto& p = *owner;
    std::lock_guard lock(p.mutex);
    for (unsigned i = 0; i < used; ++i) {
      auto& s = data[i];
      s.submission = point;
      if (!point)
        s.duration.reset();
      p.count(s.duration ? p.stats.valid_samples : p.stats.invalid_samples);
      if (p.stats.ready_samples == p.ready_limit)
        p.count(p.stats.discarded_samples);
      else
        p.ready[(p.head + p.stats.ready_samples++) % p.ready_limit] = s;
      // 契约测试在此处暂停交付，确认外部无法读到半更新的统计。
      if constexpr (!std::is_same_v<Observer, std::nullptr_t>)
        after_enqueue();
      --p.stats.pending_scopes;
    }
    --p.blocks;
    data.reset();
  }
};
}
