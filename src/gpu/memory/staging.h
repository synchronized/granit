// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once
#include "backends/device_backend.h"
#include <memory>
#include <new>

namespace granit::gpu::detail {
struct upload_page;
struct upload_slice {
  upload_page* page{};
  upload_slice* next{};
  std::uint64_t offset{}, size{}, reserved{};
  upload_slice() = default;
  upload_slice(const upload_slice&) = delete;
  upload_slice& operator=(const upload_slice&) = delete;
  ~upload_slice();
};

struct memory_pool;
struct upload_page {
  memory_pool* pool{};
  std::unique_ptr<native_resource> buffer;
  upload_page* next{};
  upload_slice* first{};
  std::uint64_t capacity{};
  bool dedicated{};

  // 活跃切片按偏移排序，归还不分配内存，也不需要按提交顺序退休。
  bool insert(upload_slice& slice, std::uint64_t alignment) noexcept {
    std::uint64_t start{};
    auto** slot = &first;
    while (*slot && ((*slot)->offset < start || (*slot)->offset - start < slice.reserved)) {
      start = (*slot)->offset + (*slot)->reserved;
      // 同页可能混有 4 字节缓冲区和 16 字节压缩块。
      if (start > UINT64_MAX - (alignment - 1))
        return false;
      start = (start + alignment - 1) & ~(alignment - 1);
      slot = &(*slot)->next;
    }
    if (start > capacity || slice.reserved > capacity - start)
      return false;
    slice.page = this;
    slice.offset = start;
    slice.next = *slot;
    *slot = &slice;
    return true;
  }
};

struct memory_pool {
  static constexpr std::uint64_t page_size = 64 * 1024;
  memory_limits limits;
  memory_account resources, staging, readback;
  std::mutex pages_lock;
  upload_page* pages{};
  explicit memory_pool(memory_limits requested) noexcept : limits(requested) {
    resources.limit = limits.resources.value_or(UINT64_MAX);
    staging.limit = requested.staging.value_or(64ull << 20);
    limits.staging = staging.limit;
    readback.limit = requested.readback.value_or(64ull << 20);
    limits.readback = readback.limit;
  }
  ~memory_pool() {
    while (pages) {
      auto* page = pages;
      pages = pages->next;
      delete page;
    }
  }

  memory_stats snapshot() noexcept {
    std::lock_guard guard(pages_lock);
    auto s = staging.snapshot();
    for (auto* page = pages; page; page = page->next) {
      if (!page->dedicated)
        s.reusable += page->capacity;
      for (auto* slice = page->first; slice; slice = slice->next) {
        s.logical += slice->size;
        if (!page->dedicated)
          s.reusable -= slice->reserved;
      }
    }
    return {resources.snapshot(), s, readback.snapshot()};
  }

  // 仅保留一张空闲常规页。独立大块在最后一次使用结束后立即归还。
  void trim(bool keep_one) noexcept {
    auto** cursor = &pages;
    while (*cursor) {
      auto* page = *cursor;
      if (!page->first && (page->dedicated || !keep_one)) {
        *cursor = page->next;
        delete page;
      } else {
        if (!page->first)
          keep_one = false;
        cursor = &page->next;
      }
    }
  }

  template <class Create, class Write>
  caors::errc upload(std::unique_ptr<upload_slice>& result, std::uint64_t size,
                     std::uint64_t alignment, Create create, Write write, unsigned copies = 1,
                     transfer_issue* rejection = nullptr) noexcept {
    using caors::errc;
    if (!copies || !size || result || !alignment || (alignment & (alignment - 1)))
      return errc::invalid_argument;
    if (size > staging.limit / copies || size > UINT64_MAX - (alignment - 1)) {
      if (rejection)
        *rejection = transfer_issue::budget_limit;
      return errc::out_of_memory;
    }
    auto slice = std::unique_ptr<upload_slice>(new (std::nothrow) upload_slice);
    if (!slice)
      return errc::out_of_memory;
    slice->size = size;
    slice->reserved = (size + alignment - 1) & ~(alignment - 1);
    std::lock_guard guard(pages_lock);
    for (auto* p = pages; p; p = p->next)
      if (!p->dedicated && p->insert(*slice, alignment))
        break;
    if (!slice->page) {
      trim(false);
      auto available = (staging.limit - staging.snapshot().backing) / copies;
      if (size > available) {
        if (rejection)
          *rejection =
              staging.snapshot().in_flight ? transfer_issue::busy : transfer_issue::budget_limit;
        return errc::out_of_memory;
      }
      auto page = std::unique_ptr<upload_page>(new (std::nothrow) upload_page);
      if (!page)
        return errc::out_of_memory;
      page->pool = this;
      page->dedicated = slice->reserved > page_size || available < slice->reserved;
      page->capacity = page->dedicated
                           ? size
                           : (available < page_size ? available & ~(alignment - 1) : page_size);
      if (page->dedicated)
        slice->reserved = size;
      page->buffer.reset(create(page->capacity, staging));
      if (!page->buffer)
        return errc::out_of_memory;
      if (page->buffer->code != errc::success) {
        if (rejection && page->buffer->issue == request_issue::budget_limit)
          *rejection = transfer_issue::budget_limit;
        return page->buffer->code;
      }
      if (!page->insert(*slice, alignment))
        return errc::backend_failure;
      page->next = pages;
      pages = page.release();
    }
    result = std::move(slice);
    return write(*result) ? errc::success : errc::backend_failure;
  }
};
inline upload_slice::~upload_slice() {
  if (!page)
    return;
  auto& pool = *page->pool;
  std::lock_guard guard(pool.pages_lock);
  auto** cursor = &page->first;
  while (*cursor != this)
    cursor = &(*cursor)->next;
  *cursor = next;
  pool.trim(true);
}
}
