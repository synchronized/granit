// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include "command/timeline.h"
#include "../../shared/cpu_profile.h"
#include <new>

namespace granit::gpu::detail {
struct observation {
  std::uint64_t domain;
  std::uint64_t serial;
  std::size_t refs{1};
  std::optional<caors::errc> code{};
  std::shared_ptr<download_state> output{};
  std::optional<bool> published{};
  std::size_t readers{};
  notification* submissions{};
  notification* downloads{};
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
void submission::subscribe(detail::notification* waiter, bool download) const noexcept {
  auto& head = download ? record_->downloads : record_->submissions;
  waiter->watch(head, true);
}
void submission::unsubscribe(detail::notification& waiter) const noexcept {
  waiter.watch(record_->submissions, false);
}
bool submission::read(caors::errc& code) const noexcept {
  if (!record_->code)
    return false;
  code = *record_->code;
  return true;
}
readback::readback(const submission& s) noexcept : work_(s) { ++work_.record_->readers; }
readback::readback(const readback& other) noexcept : readback(other.work_) {}
readback& readback::operator=(const readback& other) noexcept {
  readback copy(other);
  std::swap(work_.record_, copy.work_.record_);
  return *this;
}
readback::~readback() {
  auto& record = *work_.record_;
  if (!--record.readers) {
    // 后端仍保留映射上下文。仅观察提交结果时无需继续保留 CPU 副本。
    record.output->abandoned = true;
    record.output.reset();
  }
}
std::optional<caors::result<readback_data>> readback::status() const noexcept {
  auto& record = *work_.record_;
  if (record.code && *record.code != caors::errc::success)
    return caors::unexpected{caors::error{*record.code}};
  if (!record.published)
    return std::nullopt;
  if (!*record.published || !record.output)
    return caors::unexpected{caors::error{caors::errc::backend_failure}};
  if (record.output->code != caors::errc::success)
    return caors::unexpected{caors::error{record.output->code}};
  return record.output->data;
}
namespace detail {
void download_state::copy(const void* source) noexcept {
  if (abandoned || !source)
    return;
  caors::byte_buffer bytes;
  auto rows = block_rows;
  auto stride = data.width ? row_bytes : size;
  if (!bytes.try_reserve(rows * stride)) {
    code = caors::errc::out_of_memory;
    return;
  }
#if defined(__cpp_exceptions)
  try {
#endif
    for (std::size_t row = 0; row < rows; ++row)
      bytes.append({static_cast<const std::byte*>(source) + row * pitch, stride});
    auto frozen = std::move(bytes).freeze();
    if (frozen.failed()) {
      code = caors::errc::out_of_memory;
      return;
    }
    data.bytes = std::move(frozen).value();
    code = caors::errc::success;
#if defined(__cpp_exceptions)
  } catch (...) {
    code = caors::errc::out_of_memory;
  }
#endif
}
receipt timeline::admit(native_task& task, batch& command, operation_id operation) noexcept {
  if (!command || !*command)
    return {{admission::rejected, false}, {}, submit_issue::empty_command};
  if (isolated || gap)
    return {{admission::rejected, false}, {}, submit_issue::closed};
  if (!domain || issued == UINT64_MAX)
    return {{admission::rejected, false}, {}, submit_issue::sequence_exhausted};
  auto slots = std::span(entries).first(capacity);
  if ((*command)->streaming && capacity > 1) {
    // 在调用后端前拒绝。已退休但仍等待连续前缀的结果也占用提交槽。
    unsigned occupied = 0;
    for (const auto& slot : slots)
      if (slot.streaming && (slot.work || slot.result))
        ++occupied;
    if (occupied >= capacity - 1)
      return {{admission::rejected, false}, {}, submit_issue::capacity};
  }
  for (auto& entry : slots) {
    if (entry.work || entry.result)
      continue;
    auto* record = new (std::nothrow) observation{domain, issued + 1};
    if (!record)
      return {{admission::rejected, false}, {}, submit_issue::allocation_failed};
    record->output = (*command)->output;
    submission reserved(record);
    entry.operation = operation;
    entry.retired = false;
    entry.streaming = (*command)->streaming;
    auto decision = submit_once(submission_check::ready, command, entry.work,
                                [&task](const auto& work) noexcept { return work->start(task); });
    if (entry.work)
      (*entry.work)->admitted();
    if (entry.work && (*entry.work)->frame) {
      (*entry.work)->submitted = true;
      ++(*entry.work)->frame->submitted;
    }
    if (decision.status == admission::accepted) {
      ++issued;
      entry.result = reserved;
      return {decision, reserved};
    }
    if (decision.status == admission::indeterminate)
      isolated = true;
    return {decision,
            {},
            decision.device_lost                          ? submit_issue::device_lost
            : decision.status == admission::indeterminate ? submit_issue::admission_unknown
                                                          : submit_issue::backend_failure};
  }
  return {{admission::rejected, false}, {}, submit_issue::capacity};
}

bool timeline::poll(bool failed, execution* inspected) noexcept {
  GRANIT_PROFILE_DETAIL("gpu.poll.submissions");
  // 先收齐本轮证据，避免槽位遍历顺序决定同轮丢失时哪些提交被误报成功。
  for (auto& entry : entries) {
    if (!entry.work)
      continue;
    {
      GRANIT_PROFILE_DETAIL("gpu.submission.inspect");
      if (entry.work->get() != inspected)
        entry.current = (*entry.work)->inspect();
    }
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
    // 设备在映射期间丢失时，保留已确定的提交结果，禁止再发布尚未交付的数据。
    if (failed && record && record->output)
      record->published = false;
    if (record && !record->code) {
      record->code = failed ? caors::errc::backend_failure : progress.outcome;
      if (record->code && *record->code != caors::errc::success) {
        if (!gap || record->serial < gap)
          gap = record->serial;
        // 仅在首次确定失败时投递，等待安全证明和迟到回调不会重复记录。
        backend_error{entry.operation,
                      failed ? backend_failure::submission_lost : backend_failure::delivery_failed}
            .emit();
      }
    }
    if (record && record->code) {
      notification::send(record->submissions);
      if (*record->code != caors::errc::success || record->published)
        notification::send(record->downloads);
    }
    if (progress.safe && !entry.retired) {
      GRANIT_PROFILE_DETAIL("gpu.submission.retire");
      std::optional<completion_point> point;
      if (!failed && record && record->code == caors::errc::success)
        point = entry.result->point();
      (*entry.work)->settle(point);
      (*entry.work)->retire();
      entry.retired = true;
    }
    if (!entry.retired &&
        (failed || !record || (record->code && *record->code != caors::errc::success)))
      awaiting_safety = true;
    if ((entry.retired || (record && record->code)) && !progress.quiet)
      awaiting_callback = true;
    if (entry.retired && progress.quiet && (!record || record->code)) {
      GRANIT_PROFILE_DETAIL("gpu.submission.release");
      entry.work.reset();
    } else
      pending = true;
  }
  // 单项可以乱序返回。只合并从前缀末尾起连续成功的记录。
  {
    GRANIT_PROFILE_DETAIL("gpu.submission.prefix");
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
        // 连续成功与单项终态、载荷安全退休彼此独立。失败缺口也须立即唤醒后续点。
        if (record.serial <= prefix || (gap && record.serial >= gap)) {
          notification::send(entry.points);
          if (entry.work)
            continue;
          if (!record.published)
            record.published = record.serial <= prefix;
          notification::send(record.downloads);
          entry.result.reset();
        }
      }
    } while (changed);
  }
  return pending;
}

} // namespace detail
} // namespace granit::gpu
