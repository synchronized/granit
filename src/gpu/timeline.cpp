// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include "timeline.h"
#include <new>

namespace granit::gpu::detail {
struct observation {
  std::uint64_t domain;
  std::uint64_t serial;
  std::size_t refs{1};
  std::optional<caors::errc> code{};
};

}
namespace granit::gpu {
submission::submission(const submission& other) noexcept : record_(other.record_) {
  ++record_->refs;
}
submission& submission::operator=(const submission& other) noexcept {
  submission copy(other);
  std::swap(record_, copy.record_);
  return *this;
}
submission::~submission() {
  if (!--record_->refs)
    delete record_;
}
completion_point submission::point() const noexcept { return {record_->domain, record_->serial}; }
bool submission::read(caors::errc& code) const noexcept {
  if (!record_->code)
    return false;
  code = *record_->code;
  return true;
}
namespace detail {
receipt timeline::admit(native_task& task, batch& command) noexcept {
  if (!command || !*command || !domain || isolated || gap || issued == UINT64_MAX)
    return {};
  for (auto& entry : entries) {
    if (entry.work || entry.result)
      continue;
    auto* record = new (std::nothrow) observation{domain, issued + 1};
    if (!record)
      return {};
    submission reserved(record);
    entry.retired = false;
    auto decision = submit_once(submission_check::ready, command, entry.work,
                                [&task](const auto& work) noexcept { return work->start(task); });
    if (decision.status == admission::accepted) {
      ++issued;
      entry.result = reserved;
      return {decision, reserved};
    }
    if (decision.status == admission::indeterminate)
      isolated = true;
    return {decision, {}};
  }
  return {};
}

bool timeline::poll(bool failed) noexcept {
  // 先收齐本轮证据，避免槽位遍历顺序决定同轮丢失时哪些提交被误报成功。
  for (auto& entry : entries) {
    if (!entry.work)
      continue;
    entry.current = (*entry.work)->inspect();
    lost |= entry.current.lost;
  }
  failed |= lost;
  awaiting_safety = false;
  awaiting_callback = false;
  bool pending = false;
  for (auto& entry : entries) {
    if (!entry.work)
      continue;
    const auto& progress = entry.current;
    auto* record = entry.result ? entry.result->record_ : nullptr;
    if (record && !record->code) {
      record->code = failed ? caors::errc::backend_failure : progress.outcome;
      if (record->code && *record->code != caors::errc::success && (!gap || record->serial < gap))
        gap = record->serial;
    }
    if (progress.safe && !entry.retired) {
      (*entry.work)->retire();
      entry.retired = true;
    }
    if (!entry.retired &&
        (failed || !record || (record->code && *record->code != caors::errc::success)))
      awaiting_safety = true;
    if (entry.retired && !progress.quiet)
      awaiting_callback = true;
    if (entry.retired && progress.quiet && (!record || record->code))
      entry.work.reset();
    else
      pending = true;
  }
  // 单项可以乱序返回。只合并从前缀末尾起连续成功的记录。
  bool changed;
  do {
    changed = false;
    for (auto& entry : entries) {
      if (!entry.result)
        continue;
      auto& record = *entry.result->record_;
      if (record.serial > prefix && record.serial - 1 == prefix &&
          record.code == caors::errc::success) {
        ++prefix;
        changed = true;
      }
      if (!entry.work && (record.serial <= prefix || (gap && record.serial >= gap)))
        entry.result.reset();
    }
  } while (changed);
  return pending;
}

} // namespace detail
} // namespace granit::gpu
